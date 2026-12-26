"""Host validation of the same advisory budget used by S31 firmware."""
import subprocess
import tempfile
import unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]

class Policy(unittest.TestCase):
    def test_budget(self):
        with tempfile.TemporaryDirectory() as td:
            p=Path(td)
            (p/"test.c").write_text("""
#include "prism_dma_policy.h"
#include <assert.h>
#include <stdint.h>
int main(void) {
    assert(prism_dma_early_budget(109247,75776,32768,12288));
    assert(!prism_dma_early_budget(63251,31744,32768,12288));
    assert(!prism_dma_early_budget(73727,49152,32768,12288));
    assert(prism_dma_early_budget(73728,49152,32768,12288));
    assert(!prism_dma_early_budget(SIZE_MAX,SIZE_MAX,SIZE_MAX,12288));
    assert(!prism_dma_early_budget(100,200,1,1));
    assert(prism_dma_optional_budget(62287,31744));
    assert(!prism_dma_optional_budget(49151,31744));
    assert(!prism_dma_optional_budget(100000,16383));
    assert(!prism_dma_optional_budget(10000,20000));
    return 0;
}
""")
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                            "-I"+str(ROOT/"common/audio"),str(p/"test.c"),"-o",str(p/"test")],check=True)
            subprocess.run([str(p/"test")],check=True)

if __name__=="__main__":
    unittest.main()
