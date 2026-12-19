import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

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


if __name__ == "__main__":
    unittest.main()
