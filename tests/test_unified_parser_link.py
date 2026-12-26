"""Both legacy binary and new manifest parsers must link into one core."""
import ctypes
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

class ParserLinkTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "C compiler required")
    def test_all_four_parsers_link(self):
        sources = [
            "systems/zephyr/ui/launcher/prism_actor_runtime.c",
            "systems/zephyr/ui/launcher/prism_scene_resource.c",
            "common/theme/prism_theme_layout.c",
            "common/theme/prism_theme_scene.c",
        ]
        with tempfile.TemporaryDirectory() as folder:
            lib = Path(folder) / "parsers.so"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-shared", "-fPIC", *[str(ROOT / p) for p in sources],
                            "-o", str(lib)], check=True)
            parser = ctypes.CDLL(str(lib))
            for name in ("prism_prac_parse", "prism_prsc_parse",
                         "prism_layout_parse", "prism_scene_parse"):
                self.assertIsNotNone(getattr(parser, name))

if __name__ == "__main__":
    unittest.main()
