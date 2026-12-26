import importlib.util
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("dma", ROOT / "tools/s31_dma_planner.py")
dma = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dma)


def fixture(phases, dropped=0):
    n = len(phases)
    lines = [f"DMA PLAN BEGIN schema=1 generation=1 count={n} capacity=128 dropped={dropped} scratch_bytes=10000"]
    for i, phase in enumerate(phases):
        metrics = " ".join(f"{k}={100-i if not k.endswith('blocks') else 1}" for k in dma.METRICS)
        lines.append(f"DMA PLAN POINT seq={i} phase={phase} session=1 uptime_us={1000*i} capture_us=10 result=0 value=0 {metrics}")
    lines.append(f"DMA PLAN END generation=1 count={n}")
    return lines


class Parser(unittest.TestCase):
    def test_complete(self):
        phases = ["capture_start", "media_task_before", "media_task_after", "decoder_open_after",
                  "i2s_std_after", "output_open_after", "media_cleanup_after", "capture_stop"]
        report = dma.parse(fixture(phases), "test")
        self.assertEqual(report["result"], "CAPTURED")
        self.assertEqual(report["complete_sessions"], [1])
        self.assertEqual(report["largest_observed_drops"]["dma_free"]["dma_free"], -1)
        self.assertEqual(dma.parse(fixture(phases, 1), "overflow")["result"], "REVIEW")

    def test_truncated_and_malformed(self):
        lines = fixture(["capture_start", "capture_stop"])
        self.assertEqual(dma.parse(lines, "idle")["result"], "REVIEW")
        with self.assertRaises(ValueError):
            dma.parse(lines[:-1], "bad")
        with self.assertRaises(ValueError):
            dma.parse([lines[0], lines[1], lines[2].replace("seq=1", "seq=0"), lines[3]], "bad")

    def test_overlapping(self):
        lines = fixture(["capture_start", "capture_stop"])
        lines[1] = lines[1].replace("capture_us=10", "capture_us=2000")
        report = dma.parse(lines, "overlap")
        self.assertTrue(report["adjacent_deltas"][0]["overlap"])
        self.assertIsNone(report["largest_observed_drops"]["dma_free"])


@unittest.skipUnless(shutil.which("gcc"), "host gcc not available")
class Firmware(unittest.TestCase):
    def test_bounded_capture(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            headers = {
                "esp_heap_caps.h": """
#include <stddef.h>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_DMA 4
#define MALLOC_CAP_SPIRAM 8
typedef struct {size_t total_free_bytes, largest_free_block, allocated_blocks;} multi_heap_info_t;
void heap_caps_get_info(multi_heap_info_t *, unsigned);
void *heap_caps_calloc(size_t,size_t,unsigned);
void heap_caps_free(void *);
""",
                "esp_timer.h": "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
                "freertos/FreeRTOS.h": """
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
void mock_enter(int *);
void mock_exit(int *);
#define portENTER_CRITICAL(p) mock_enter(p)
#define portEXIT_CRITICAL(p) mock_exit(p)
""",
                "freertos/task.h": "",
                "aster/aster.h": "#define ASTER_EINVAL -1\n#define ASTER_EBUSY -2\n#define ASTER_ENOMEM -3\n#define ASTER_ESTATE -4\n",
            }
            for name, content in headers.items():
                out = root / name
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_text(content)
            (root / "main.c").write_text("""
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include "esp_heap_caps.h"
#include "prism_dma_planner.h"
static int scans, allocs, frees, locked;
void mock_enter(int *p) {assert(!locked); locked=1; (void)p;}
void mock_exit(int *p) {assert(locked); locked=0; (void)p;}
void heap_caps_get_info(multi_heap_info_t *h,unsigned caps) {
    assert(!locked); ++scans; h->total_free_bytes=100; h->largest_free_block=80; h->allocated_blocks=caps;
}
void *heap_caps_calloc(size_t n,size_t s,unsigned c) {
    assert(!locked && c==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)); ++allocs; return calloc(n,s);
}
void heap_caps_free(void *p) {assert(!locked); ++frees; free(p);}
int64_t esp_timer_get_time(void) {static int64_t t; return ++t;}
static int cmd(char *s) {return prism_dma_planner_command(1,&s);}
int main(void) {
    PRISM_DMA_POINT("off",0,0); assert(scans==0);
    assert(!cmd("start") && allocs==1 && scans==3);
    assert(cmd("start") && cmd("dump") && cmd("clear"));
    PRISM_DMA_SESSION(1); PRISM_DMA_POINT("test",0,7); assert(scans==6);
    assert(!cmd("stop") && scans==9);
    PRISM_DMA_POINT("off",0,0); assert(scans==9);
    assert(!cmd("dump")); assert(!cmd("clear") && frees==1);
    assert(!cmd("start"));
    for(int i=0;i<140;i++) PRISM_DMA_POINT("overflow",0,0);
    assert(!cmd("stop") && !cmd("dump") && !cmd("clear"));
    assert(allocs==2 && frees==2); return 0;
}
""")
            exe = root / "test"
            subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-DASTER_S31_DMA_PLANNER=1", "-I", str(root),
                            "-I", str(ROOT / "common/audio"),
                            str(ROOT / "systems/espidf/components/aster_audio/prism_dma_planner.c"),
                            str(root / "main.c"), "-o", str(exe)], check=True)
            output = subprocess.check_output([str(exe)], text=True)
            first, second = output.split("DMA PLAN BEGIN ")[1:]
            a = dma.parse(("DMA PLAN BEGIN " + first).splitlines(), "c")
            b = dma.parse(("DMA PLAN BEGIN " + second).splitlines(), "c")
            self.assertEqual([p["phase"] for p in a["samples"]], ["capture_start", "test", "capture_stop"])
            self.assertEqual(a["samples"][1]["value"], 7)
            self.assertEqual(b["capture"]["count"], 128)
            self.assertEqual(b["capture"]["dropped"], 14)
            self.assertEqual(b["capture"]["generation"], 2)


if __name__ == "__main__":
    unittest.main()
