#!/usr/bin/env python3
"""Verify the exact Prism multi-repository workspace and the shared ABI contract."""
import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCK_PATH = ROOT / "config/prism-workspace.lock.json"


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def git(root, *args):
    return subprocess.check_output(
        ["git", "-C", str(root), *args], text=True, stderr=subprocess.STDOUT
    ).strip()


def canonical_repository(url):
    value = url.strip()
    if value.startswith("git@github.com:"):
        value = "https://github.com/" + value.split(":", 1)[1]
    elif value.startswith("ssh://git@github.com/"):
        value = "https://github.com/" + value.split("github.com/", 1)[1]
    value = value.removesuffix(".git").rstrip("/")
    return value.removeprefix("https://github.com/")


def load_lock(path=LOCK_PATH):
    lock = json.loads(Path(path).read_text(encoding="utf-8"))
    if lock.get("schema") != 1 or lock.get("milestone") != "P1.3.3.0e":
        raise ValueError("Unsupported Prism workspace lock schema or milestone")
    repositories = lock.get("repositories")
    if not isinstance(repositories, list) or not repositories:
        raise ValueError("Workspace lock has no repositories")
    ids = [item.get("id") for item in repositories]
    if len(ids) != len(set(ids)):
        raise ValueError("Workspace lock contains duplicate repository IDs")
    for item in repositories:
        revision = item.get("revision", "")
        if not re.fullmatch(r"[0-9a-f]{40}", revision):
            raise ValueError("Invalid pinned commit for " + str(item.get("id")))
        if not item.get("repository") or not item.get("path"):
            raise ValueError("Repository identity/path missing for " + str(item.get("id")))
        if Path(item["path"]).is_absolute():
            raise ValueError("Workspace paths must be relative: " + item["id"])
    return lock


def verify_repositories(lock, require_clean=False):
    result = {}
    for item in lock["repositories"]:
        root = (ROOT / item["path"]).resolve()
        if not root.is_dir():
            raise ValueError(f"{item['id']} checkout not found: {root}")
        actual = git(root, "rev-parse", "HEAD")
        if actual != item["revision"]:
            raise ValueError(
                f"{item['id']} revision mismatch: expected {item['revision']}, got {actual}"
            )
        remote = canonical_repository(git(root, "remote", "get-url", "origin"))
        if remote.lower() != item["repository"].lower():
            raise ValueError(
                f"{item['id']} origin mismatch: expected {item['repository']}, got {remote}"
            )
        dirty = bool(git(root, "status", "--porcelain"))
        if require_clean and dirty:
            raise ValueError(f"{item['id']} checkout is dirty")
        result[item["id"]] = {"path": str(root), "revision": actual, "dirty": dirty}
    return result


def verify_contract(lock):
    sdk = (ROOT / next(x["path"] for x in lock["repositories"] if x["id"] == "prism-sdk")).resolve()
    contract = lock["contract"]
    sdk_lock_path = sdk / contract["sdk_lock"]
    sdk_lock = json.loads(sdk_lock_path.read_text(encoding="utf-8"))
    if sdk_lock.get("product") != contract["product"] or sdk_lock.get("abi") != contract["abi"]:
        raise ValueError("Prism SDK contract identity/ABI differs from workspace lock")
    for name, expected in sdk_lock.get("sha256", {}).items():
        path = sdk / name
        if not path.is_file() or sha256(path) != expected:
            raise ValueError("Prism SDK contract lock mismatch: " + name)

    firmware_header = ROOT / contract["firmware_header"]
    sdk_header = sdk / contract["sdk_header"]
    if firmware_header.read_bytes() != sdk_header.read_bytes():
        raise ValueError("PrismOS and prism-sdk system.h differ")
    header_digest = sha256(firmware_header)
    if header_digest != contract["system_header_sha256"]:
        raise ValueError("system.h digest differs from workspace lock")
    if sdk_lock["sha256"].get(contract["sdk_header"]) != header_digest:
        raise ValueError("SDK lock does not pin the shared system.h bytes")

    version_text = firmware_header.read_text(encoding="utf-8")
    parts = [
        re.search(r"#define\s+ASTER_ABI_" + key + r"\s+(\d+)", version_text)[1]
        for key in ("MAJOR", "MINOR", "PATCH")
    ]
    if ".".join(parts) != contract["abi"]:
        raise ValueError("Firmware ABI version differs from workspace lock")

    from export_contract import bundle_files

    generated_api = bundle_files()["contract/api.json"]
    sdk_api = (sdk / contract["api_file"]).read_bytes()
    if generated_api != sdk_api:
        raise ValueError("PrismOS exported runtime API differs from prism-sdk")
    if sha256(sdk / contract["api_file"]) != contract["api_sha256"]:
        raise ValueError("Runtime API digest differs from workspace lock")


def verify_release_matrix(lock):
    matrix = json.loads((ROOT / "contract/release-matrix.json").read_text(encoding="utf-8"))
    by_id = {item["id"]: item for item in lock["repositories"]}
    for key, repo_id in (("sdk", "prism-sdk"), ("apps", "prism-apps"), ("simulator", "prism-sim")):
        item = by_id[repo_id]
        if matrix[key].get("repository") != item["repository"]:
            raise ValueError("Release matrix repository differs for " + key)
        if matrix[key].get("revision") != item["revision"]:
            raise ValueError("Release matrix revision differs for " + key)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--require-clean", action="store_true")
    args = parser.parse_args()
    try:
        lock = load_lock()
        repositories = verify_repositories(lock, args.require_clean)
        verify_contract(lock)
        verify_release_matrix(lock)
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Prism workspace check failed: {error}", file=sys.stderr)
        return 1
    print("Prism workspace: PASS")
    for name, item in repositories.items():
        state = "dirty" if item["dirty"] else "clean"
        print(f"  {name}: {item['revision']} ({state})")
    print(f"  ABI: {lock['contract']['abi']} (headers and runtime API match)")
    print("  release matrix: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
