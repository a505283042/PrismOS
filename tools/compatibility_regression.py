#!/usr/bin/env python3
"""P1.3.3.0f: build and verify isolated S31 compatibility packages.

This is an offline package gate, not a hardware or GUI acceptance result.
The locked Linux x86-64 SDK toolchain is used on Ubuntu/WSL or Linux CI.
No device is opened, no signing key is used, and no resource is published.
"""
import argparse
import hashlib
import json
import os
import platform
import struct
import subprocess
import sys
import tomllib
from datetime import datetime, timezone
from pathlib import Path

import check_workspace

ROOT = Path(__file__).resolve().parents[1]
TARGET = "riscv"
HARDWARE = "fakepod-s31"
# The existing SDK demos and acceptance fixtures remain separate from HiFi.
PROJECTS = (
    ("prism-sdk", "apps/hello", "aster.hello", ("aot", "wasm")),
    ("prism-sdk", "apps/game.2048", "aster.game.2048", ("aot", "wasm")),
    ("prism-sdk", "apps/imucube", "aster.imucube", ("aot", "wasm")),
    ("prism-sdk", "apps/s31-gfx-acceptance", "aster.s31.gfx.acceptance", ("aot",)),
    ("prism-sdk", "apps/s31-surface-acceptance", "aster.s31.surface.acceptance", ("aot",)),
    ("prism-apps", "HiFiPlayer", "aster.hifi", ("aot", "wasm")),
)
MANUAL_GATES = {
    "windows_desktop": "PENDING: Windows native shell/APP launch, playback, lyrics, virtual IMU, background/return and screenshots",
    "s31_device": "PENDING: board boot, install, app lifecycle, media, IMU, GFX and Surface acceptance; no auto deployment",
    "font_theme": "PENDING: system/external HiFi fonts and FLUX fallback on Windows and S31; external theme runtime not implemented",
}


def file_sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def asset_names(blob):
    require(len(blob) >= 16 and blob[:4] == b"ASTR", "invalid ASTR header")
    version, count = struct.unpack_from("<HH", blob, 4)
    table_end = 16 + count * 12
    require(version == 1 and count <= 64 and table_end <= len(blob), "invalid ASTR table")
    names = []
    for i in range(count):
        name, data, size = struct.unpack_from("<III", blob, 16 + i * 12)
        require(table_end <= name < data <= len(blob) and size <= len(blob) - data,
                "invalid ASTR entry bounds")
        end = blob.find(b"\0", name, data)
        require(end > name, "invalid ASTR asset name")
        names.append(blob[name:end].decode("utf-8"))
    require(len(names) == len(set(names)), "duplicate ASTR asset path")
    return sorted(names)


def inspect_package(path, app, hardware, expected_format, mode):
    """Additional physical-board and mode checks after the SDK verifier."""
    raw = path.read_bytes()
    require(len(raw) >= 64 and raw[:4] == b"ASTP", "invalid ASTP header")
    version, header, flags = struct.unpack_from("<HHI", raw, 4)
    require(version == 1 and header in (64, 72) and len(raw) >= header,
            "invalid ASTP version/header")
    # ASTP bit 0 denotes signature; bit 2 denotes an ASTR resource section.
    require(not (flags & 1), "compatibility packages must be unsigned")
    require(not (flags & ~4), "unknown or reserved ASTP flags")

    def section(offset, size):
        if size == 0:
            return b""
        require(offset >= header and offset + size <= len(raw), "invalid ASTP section bounds")
        return raw[offset:offset + size]

    mo, ml, wo, wl, ao, al, at = struct.unpack_from("<7I", raw, 12)
    manifest = json.loads(section(mo, ml).decode("utf-8"))
    wasm, aot = section(wo, wl), section(ao, al)
    require(wasm[:8] == b"\x00asm\x01\x00\x00\x00", "missing WASM v1 code")
    require(manifest.get("id") == app["id"] and manifest.get("version") == app["version"],
            "package id/version differs from source")
    require(manifest.get("target_id") == TARGET, "wrong CPU target")
    boards = manifest.get("supported_boards", [])
    require(not boards or HARDWARE in boards, "package excludes FakePod S31")
    require(set(manifest.get("requires", [])) <= set(hardware["capabilities"]),
            "required capability absent in physical board descriptor")
    memory = manifest.get("memory", {})
    limit = hardware["memory"]["max_linear"]
    require(max(memory.get("initial", 0), memory.get("max", 0)) <= limit,
            "package exceeds physical board linear-memory limit")
    if mode == "aot":
        require(at == 2 and len(aot) >= 8 and aot[:4] == b"\x00aot",
                "missing RISC-V AOT code")
        actual_format = struct.unpack_from("<I", aot, 4)[0]
        require(actual_format == expected_format, "wrong WAMR AOT format")
    else:
        require(mode == "wasm" and not aot and at == 0, "WASM-only build contains AOT")
        actual_format = None
    assets = []
    asl = 0
    if header == 72:
        aso, asl = struct.unpack_from("<II", raw, 64)
        if asl:
            assets = asset_names(section(aso, asl))
    require(bool(flags & 4) == bool(asl), "ASTR flag/length mismatch")
    require(assets == sorted(set(app.get("assets", []))), "ASTR inventory differs from source manifest")
    if app["id"] == "aster.hifi":
        require(not {"paper-serif.bin", "paper-bold.bin"} & {Path(p).name for p in assets},
                "HiFi dedicated font data must remain outside the APP package")
    return {
        "id": manifest["id"], "version": manifest["version"], "mode": mode,
        "abi": manifest["abi"], "target": TARGET, "hardware": HARDWARE,
        "package_bytes": len(raw), "wasm_bytes": wl, "aot_bytes": al,
        "aot_target": at, "aot_format": actual_format, "assets": assets,
        "sha256": hashlib.sha256(raw).hexdigest(),
    }


def run_logged(command, cwd, env, log, timeout=900):
    with log.open("w", encoding="utf-8") as output:
        output.write("Command: " + repr([str(x) for x in command]) + "\n\n")
        output.flush()
        result = subprocess.run(command, cwd=cwd, env=env, stdout=output,
                                stderr=subprocess.STDOUT, timeout=timeout, check=False)
    if result.returncode:
        raise RuntimeError(f"command failed ({result.returncode}); see {log}")


def pinned_toolchain(sdk, env):
    require(platform.system() == "Linux" and platform.machine().lower() in ("x86_64", "amd64"),
            "use Linux x86-64 or WSL Ubuntu for this regression")
    catalog = json.loads((sdk / "toolchains/catalog.json").read_text(encoding="utf-8"))
    matrix = json.loads((ROOT / "contract/release-matrix.json").read_text(encoding="utf-8"))
    profile_id = catalog["boards"][TARGET]["profile"]
    require(profile_id == matrix["s31_toolchain_profile"], "S31 catalog/matrix profile mismatch")
    profile = catalog["profiles"][profile_id]
    host = profile["hosts"]["linux-x64"]
    wasi, wamrc = sdk / host["wasi"], sdk / host["wamrc"]
    require((wasi / "bin/clang").is_file(), "locked WASI SDK not present")
    require(wamrc.is_file() and file_sha(wamrc) == host["wamrc_sha256"], "locked wamrc digest mismatch")
    env["ASTER_WASI_SDK"] = str(wasi)
    env["ASTER_WAMRC"] = str(wamrc)
    return {"profile": profile_id, "aot_format": profile["aot_format"],
            "wasi_sdk": profile["wasi_sdk"], "wamrc_sha256": file_sha(wamrc)}


def write_report(out, report):
    (out / "report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n",
                                    encoding="utf-8")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="new output directory (must not exist)")
    args = parser.parse_args(argv)
    out = args.out.resolve()
    # Never run Python -O: the SDK verifier uses assertions.
    if not __debug__:
        parser.error("run without -O")
    out.mkdir(parents=True, exist_ok=False)
    logs = out / "logs"
    logs.mkdir()
    env = dict(os.environ)
    for key in ("ASTER_SIGN_KEY", "PYTHONOPTIMIZE"):
        env.pop(key, None)
    env.update(PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1")
    report = {"schema": 1, "milestone": "P1.3.3.0f", "scope": "S31 offline package gate",
              "created_utc": datetime.now(timezone.utc).isoformat(), "status": "FAIL",
              "packages": [], "manual_gates": MANUAL_GATES}
    try:
        # Keep the exact seven-repository dependency gate authoritative.
        run_logged([sys.executable, "-X", "utf8", str(ROOT / "tools/check_workspace.py")],
                   ROOT, env, logs / "workspace.log")
        lock = check_workspace.load_lock()
        repositories = check_workspace.verify_repositories(lock)
        report["repositories"] = {key: rec["revision"] for key, rec in repositories.items()}
        sdk = check_workspace.peer_root(lock, "prism-sdk")
        report["toolchain"] = pinned_toolchain(sdk, env)
        board = json.loads((sdk / "hardware/fakepod-s31.json").read_text(encoding="utf-8"))
        require(board["cpu"] == TARGET and board["id"] == HARDWARE, "incorrect hardware descriptor")
        for repo, relative, app_id, modes in PROJECTS:
            project = check_workspace.peer_root(lock, repo) / relative
            for mode in modes:
                row = {"id": app_id, "mode": mode, "status": "FAIL"}
                report["packages"].append(row)
                log_prefix = f"{app_id}-{mode}"
                try:
                    config = tomllib.loads((project / "app.toml").read_text(encoding="utf-8"))
                    app = config["app"]
                    require(app["id"] == app_id, "project ID differs from regression inventory")
                    workspace = out / mode
                    mode_env = dict(env, ASTER_WORKSPACE=str(workspace))
                    pkg = workspace / "dist" / TARGET / HARDWARE / f"{app_id}.ast"
                    require(not pkg.exists(), "existing package cannot count as new build")
                    build = [sys.executable, "-X", "utf8", str(sdk / "tools/build.py"),
                             str(project), "--target", TARGET, "--hardware", HARDWARE,
                             "--aot" if mode == "aot" else "--no-aot"]
                    run_logged(build, sdk, mode_env, logs / f"{log_prefix}-build.log")
                    run_logged([sys.executable, "-X", "utf8", str(sdk / "tools/verify_ast.py"),
                                "--target", TARGET, str(pkg)], sdk, mode_env,
                               logs / f"{log_prefix}-verify.log")
                    evidence = inspect_package(pkg, app, board, report["toolchain"]["aot_format"], mode)
                    row.update(evidence, status="PASS", path=pkg.relative_to(out).as_posix())
                except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired,
                        KeyError, struct.error) as error:
                    row["error"] = str(error)
                    print(f"  {error}", flush=True)
                print(f"{row['status']} {app_id} {mode}", flush=True)
                write_report(out, report)
        if all(row["status"] == "PASS" for row in report["packages"]):
            report["status"] = "PASS"
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError,
            subprocess.TimeoutExpired, KeyError) as error:
        report["error"] = str(error)
        print(f"FAIL {error}", file=sys.stderr)
    write_report(out, report)
    print(f"S31 package gate: {report['status']}; report: {out / 'report.json'}")
    return 0 if report["status"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
