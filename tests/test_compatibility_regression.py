import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from compatibility_regression import inspect_package, main, PROJECTS


APP = {"id": "aster.hifi", "version": "0.5.0-alpha.12", "assets": ["text/gbk.bin"]}
BOARD = {"capabilities": ["display", "touch", "media-player"], "memory": {"max_linear": 8388608}}


def package(*, mode="aot", target=2, fmt=6, flags=4, app=APP, changes=None, assets=None):
    manifest = {"id": app["id"], "version": app["version"], "target_id": "riscv",
                "abi": {"target": "4.5.0", "min": "4.5"}, "requires": ["display"],
                "memory": {"initial": 65536}, "supported_boards": ["fakepod-s31"]}
    manifest.update(changes or {})
    manifest = json.dumps(manifest).encode()
    wasm = b"\0asm\1\0\0\0"
    aot = b"\0aot" + struct.pack("<I", fmt) if mode == "aot" else b""
    names = list(app.get("assets", [])) if assets is None else assets
    strings = b""
    table = b""
    start = 16 + len(names) * 12
    for name in names:
        strings += name.encode() + b"\0"
    for i, name in enumerate(names):
        name_off = start + sum(len(x.encode()) + 1 for x in names[:i])
        table += struct.pack("<III", name_off, start + len(strings) + i, 1)
    ast_assets = b"ASTR" + struct.pack("<HH", 1, len(names)) + b"\0" * 8 + table + strings + b"x" * len(names)
    header = bytearray(72)
    header[:4] = b"ASTP"
    struct.pack_into("<HHI", header, 4, 1, 72, flags)
    mo = len(header)
    wo = mo + len(manifest)
    ao = wo + len(wasm)
    aso = ao + len(aot)
    struct.pack_into("<7I", header, 12, mo, len(manifest), wo, len(wasm),
                     ao if aot else 0, len(aot), target if aot else 0)
    struct.pack_into("<II", header, 64, aso, len(ast_assets))
    return bytes(header) + manifest + wasm + aot + ast_assets


class PackageRegressionTests(unittest.TestCase):
    def inspect(self, contents, mode="aot", app=APP):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "fixture.ast"
            path.write_bytes(contents)
            return inspect_package(path, app, BOARD, 6, mode)

    def test_aot_and_wasm_are_distinct_and_hash_recorded(self):
        aot = self.inspect(package())
        self.assertEqual(aot["aot_format"], 6)
        self.assertEqual(aot["aot_target"], 2)
        self.assertEqual(len(aot["sha256"]), 64)
        self.assertEqual(aot["assets"], ["text/gbk.bin"])
        with self.assertRaisesRegex(ValueError, "flag/length mismatch"):
            self.inspect(package(flags=0))
        wasm = self.inspect(package(mode="wasm"), "wasm")
        self.assertEqual(wasm["aot_bytes"], 0)
        self.assertIsNone(wasm["aot_format"])

    def test_missing_or_wrong_aot_is_failure(self):
        for raw, pattern in [(package(mode="wasm"), "missing RISC-V AOT"),
                             (package(target=1), "missing RISC-V AOT"),
                             (package(fmt=5), "wrong WAMR AOT format")]:
            with self.subTest(pattern=pattern), self.assertRaisesRegex(ValueError, pattern):
                self.inspect(raw)
        with self.assertRaisesRegex(ValueError, "contains AOT"):
            self.inspect(package(), "wasm")

    def test_wrong_version_target_board_or_capability_is_failure(self):
        for fields, pattern in [
            ({"version": "old"}, "id/version"),
            ({"target_id": "xtensa"}, "CPU target"),
            ({"supported_boards": ["osptek-p4"]}, "excludes"),
            ({"requires": ["unsupported"]}, "absent"),
            ({"memory": {"max": 16777216}}, "memory limit"),
        ]:
            with self.subTest(fields=fields), self.assertRaisesRegex(ValueError, pattern):
                self.inspect(package(changes=fields))

    def test_asset_list_is_checked_and_fonts_are_external(self):
        with self.assertRaisesRegex(ValueError, "inventory differs"):
            self.inspect(package(assets=["other.bin"]))
        wrong_app = dict(APP, assets=["text/paper-serif.bin"])
        with self.assertRaisesRegex(ValueError, "dedicated font data"):
            self.inspect(package(app=wrong_app), app=wrong_app)

    def test_invalid_header_bounds_and_signing_are_failure(self):
        with self.assertRaisesRegex(ValueError, "header"):
            self.inspect(b"bad")
        with self.assertRaisesRegex(ValueError, "bounds"):
            self.inspect(package()[:-1])
        with self.assertRaisesRegex(ValueError, "unsigned"):
            self.inspect(package(flags=1))

    def test_existing_output_is_never_reused(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(FileExistsError):
                main(["--out", folder])

    def test_regression_inventory(self):
        self.assertEqual(sum("aot" in item[3] for item in PROJECTS), 6)
        self.assertEqual(sum("wasm" in item[3] for item in PROJECTS), 4)
        self.assertEqual(len({item[2] for item in PROJECTS}), len(PROJECTS))


if __name__ == "__main__":
    unittest.main()
