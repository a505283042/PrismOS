import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from s31_weather_accept import matches, audio_findings
from test_s31_fairy_baseline import records
from s31_fairy_baseline import Parser


class WeatherAccept(unittest.TestCase):
    def test_applied_not_just_requested(self):
        lines = records(theme="prism.scene")
        lines[-1:-1] = [
            "FAIRY SCENE ready=1 worker=1 layered=1 live=600000 peak=600000 frames=5 prefetch=2 cache_hits=3 pressure=0 hold_ms=0",
            "FAIRY ENV weather=4 particles=12 updates=10 skips=0 limit=24 bytes=100 cloud_mask=3 cloud_bytes=100 cloud_slots=4 period=1 night=1 applied_weather=4 applied_night=1 test_weather=4 test_period=2",
        ]
        parser = Parser()
        sample = [s for l in lines if (s := parser.feed(l)) is not None][0]
        self.assertTrue(matches(sample, "rain", "night", True))
        self.assertFalse(matches(sample, "rain", "day"))
        sample["ENV"]["applied_weather"] = 1
        self.assertFalse(matches(sample, "rain", "night"))
        sample["ENV"]["applied_weather"] = 4
        sample["ENV"]["cloud_mask"] = 2
        self.assertFalse(matches(sample, "rain", "night", True))
        self.assertTrue(matches(sample, "rain", "night"))
        self.assertFalse(audio_findings(sample, sample, None))
        self.assertTrue(audio_findings(sample, sample, 96000))


if __name__ == "__main__":
    unittest.main()
