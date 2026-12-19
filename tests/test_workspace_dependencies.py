import json
import sys
import unittest
import tempfile
from unittest.mock import patch
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import check_workspace
from check_workspace import canonical_repository, load_lock


class WorkspaceDependencyLockTests(unittest.TestCase):
    def test_all_peer_repositories_are_pinned_to_full_commits(self):
        lock = load_lock(ROOT / "config/prism-workspace.lock.json")
        expected = {
            "prism-sdk",
            "prism-apps",
            "prism-sim",
            "prism-themes",
            "prism-fonts",
            "prism-releases",
        }
        self.assertEqual({item["id"] for item in lock["repositories"]}, expected)
        for item in lock["repositories"]:
            self.assertRegex(item["revision"], r"^[0-9a-f]{40}$")
            self.assertFalse(Path(item["path"]).is_absolute())

    def test_abi_and_release_matrix_are_bound_to_same_contract(self):
        lock = load_lock(ROOT / "config/prism-workspace.lock.json")
        self.assertEqual(lock["contract"]["abi"], "4.5.0")
        sdk = next(item for item in lock["repositories"] if item["id"] == "prism-sdk")
        apps = next(item for item in lock["repositories"] if item["id"] == "prism-apps")
        sim = next(item for item in lock["repositories"] if item["id"] == "prism-sim")
        matrix = json.loads((ROOT / "contract/release-matrix.json").read_text(encoding="utf-8"))
        self.assertEqual(matrix["sdk"]["repository"], sdk["repository"])
        self.assertEqual(matrix["sdk"]["revision"], sdk["revision"])
        self.assertEqual(matrix["apps"]["repository"], apps["repository"])
        self.assertEqual(matrix["apps"]["revision"], apps["revision"])
        self.assertEqual(matrix["simulator"]["repository"], sim["repository"])
        self.assertEqual(matrix["simulator"]["revision"], sim["revision"])

    def test_branch_names_are_metadata_not_dependency_selectors(self):
        lock = load_lock(ROOT / "config/prism-workspace.lock.json")
        self.assertTrue(lock["policy"]["branch_names_are_metadata_only"])
        self.assertFalse(lock["policy"]["automatic_branch_updates"])
        self.assertEqual(lock["policy"]["dependency_resolution"], "exact-commit")

    def test_ssh_and_https_remote_urls_normalize_to_same_repository(self):
        self.assertEqual(canonical_repository("git@github.com:a505283042/prism-sdk.git"),
                         "a505283042/prism-sdk")
        self.assertEqual(canonical_repository("https://github.com/a505283042/prism-sdk"),
                         "a505283042/prism-sdk")

    def test_firmware_is_bound_to_exact_source(self):
        lock = load_lock()
        source = lock["firmware_source"]
        self.assertEqual(source["repository"], "a505283042/PrismOS")
        self.assertRegex(source["revision"], r"^[0-9a-f]{40}$")
        self.assertEqual(source["policy"], "source-exact-metadata-only-descendants")
        with patch.object(check_workspace, "verify_checkout", return_value=("f" * 40, False)):
            with patch.object(check_workspace, "git", side_effect=["", "README.md"]):
                self.assertEqual(check_workspace.verify_firmware(lock)["source_revision"], source["revision"])
            with patch.object(check_workspace, "git", side_effect=["", "systems/espidf/runtime.c"]):
                with self.assertRaisesRegex(ValueError, "source differs"):
                    check_workspace.verify_firmware(lock)

    def test_crlf_checkout_has_same_contract_digest(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "header.h"
            path.write_bytes(b"a\r\nb\r\n")
            digest = check_workspace.sha256(path)
            path.write_bytes(b"a\nb\n")
            self.assertEqual(check_workspace.sha256(path), digest)

    def test_lock_rejects_path_escape_and_duplicate_repository(self):
        for mutate in (
            lambda lock: lock["repositories"][0].update(path="../../other"),
            lambda lock: lock["repositories"].append(lock["repositories"][0]),
        ):
            lock = load_lock()
            mutate(lock)
            with tempfile.TemporaryDirectory() as folder:
                path = Path(folder) / "lock.json"
                path.write_text(json.dumps(lock), encoding="utf-8")
                with self.assertRaises(ValueError):
                    load_lock(path)

    def test_release_matrix_includes_s31_toolchain_and_sdk_digest(self):
        lock = load_lock()
        matrix = json.loads((ROOT / "contract/release-matrix.json").read_text(encoding="utf-8"))
        self.assertEqual(matrix["s31_toolchain_profile"], "esp32p4-wamr-2.4.3-v6")
        self.assertRegex(matrix["toolchain_catalog_sha256"], r"^[0-9a-f]{64}$")
        self.assertRegex(lock["contract"]["sdk_lock_sha256"], r"^[0-9a-f]{64}$")
        self.assertFalse(lock["policy"]["external_resource_publishing_enabled"])


if __name__ == "__main__":
    unittest.main()
