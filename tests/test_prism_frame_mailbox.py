"""Host concurrency test for S31 UI/worker frame ownership."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class PrismFrameMailbox(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "cc required")
    def test_mailbox_ownership(self):
        with tempfile.TemporaryDirectory() as td:
            exe = pathlib.Path(td) / "mailbox"
            subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-pthread", "-I" + str(ROOT / "systems/zephyr/ui/launcher"),
                            str(ROOT / "tests/prism_frame_mailbox_host.c"), "-o", str(exe)],
                           check=True, timeout=30)
            subprocess.run([str(exe)], check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
