"""Protocol regression tests for APP lifecycle capture."""
import importlib.util
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location("lifecycle", Path(__file__).resolve().parents[1] /
                                             "tools/s31_app_memory_lifecycle.py")
M = importlib.util.module_from_spec(spec)
spec.loader.exec_module(M)


def record(cycle, phase, stamp, free=10000):
    return (f"APP MEM phase={phase} cycle={cycle} uptime_us={stamp} internal_free={free} "
            "internal_largest=5000 internal_blocks=10 dma_free=8000 dma_largest=4000 "
            "psram_free=20000 psram_largest=15000 psram_blocks=20")


def cycle(c, first=10000, final=9900, terminal="after_first_idle_pump", result=0):
    t = c * 100
    return [record(c, M.REQUIRED[0], t, first), record(c, M.REQUIRED[1], t+1),
            record(c, "after_runtime_run", t+2), f"APP MEM RESULT cycle={c} result={result}",
            record(c, M.REQUIRED[2], t+3), record(c, M.REQUIRED[3], t+4),
            record(c, terminal, t+5, final)]


def report(lines, expected=1):
    p = M.Parser()
    for line in lines:
        p.feed(line)
    p.finish()
    return M.summarize(p, expected, "test")


class Lifecycle(unittest.TestCase):
    def test_complete_and_drift(self):
        r = report(cycle(1) + cycle(2, first=9900, final=9950), 2)
        self.assertEqual(r["result"], "CAPTURED")
        self.assertEqual(r["cycle_summaries"][0]["first_pump_delta_bytes"]["internal_free"], -100)
        self.assertEqual(r["pre_app_drift_bytes"]["internal_free"], -100)

    def test_handoff_and_failure(self):
        r = report(cycle(1, terminal="remount_skipped") + cycle(2, result=-1))
        self.assertEqual(r["result"], "REVIEW")
        self.assertIsNone(r["cycle_summaries"][0]["first_pump_delta_bytes"])

    def test_incomplete_duplicate_missing_result_reboot(self):
        lines = cycle(1)
        for bad in [lines[:-1], lines[:3]+lines[4:], lines[:2]+[lines[1]]+lines[2:],
                    lines[:5]+[lines[5].replace("cycle=1","cycle=2")]+lines[6:],
                    lines+cycle(1)]:
            self.assertEqual(report(bad)["result"], "INCOMPLETE", bad)


if __name__ == "__main__":
    unittest.main()
