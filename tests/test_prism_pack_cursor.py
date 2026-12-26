"""Host file-position and sequential PRAP cursor regression."""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parents[1]


class PrismPackCursor(unittest.TestCase):
    @unittest.skipUnless(shutil.which(os.environ.get("CC","cc")), "C compiler required")
    def test_two_handles_and_short_reads(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe=pathlib.Path(tmp)/("cursor.exe" if os.name=="nt" else "cursor")
            subprocess.run([os.environ.get("CC","cc"),"-std=c11","-Wall","-Wextra","-Werror",
                "-I"+str(ROOT/"systems/zephyr/ui/launcher"),str(ROOT/"tests/prism_pack_cursor_host.c"),
                "-o",str(exe)],check=True,timeout=30)
            subprocess.run([str(exe)],check=True,timeout=30)


if __name__=="__main__":
    unittest.main()
