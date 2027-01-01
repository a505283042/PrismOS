import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from s31_weather_accept import matches, audio_findings, audio_ready, render_findings, screen_off
import argparse
import copy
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
        off=copy.deepcopy(sample)
        off["THEME"]["off"]=1
        self.assertTrue(screen_off(sample,off,sample))
        self.assertFalse(screen_off(sample,sample))
        self.assertFalse(matches(off,"rain","night",True))
        sample["ENV"]["applied_weather"] = 1
        self.assertFalse(matches(sample, "rain", "night"))
        sample["ENV"]["applied_weather"] = 4
        sample["ENV"]["cloud_mask"] = 2
        self.assertFalse(matches(sample, "rain", "night", True))
        self.assertTrue(matches(sample, "rain", "night"))
        self.assertFalse(audio_findings(sample, sample, None))
        self.assertTrue(audio_findings(sample, sample, 96000))

    def test_track_boundary_and_stable_window(self):
        p=Parser()
        s=[x for l in records(theme="prism.scene") if (x:=p.feed(l)) is not None][0]
        s["PLAYER"].update(rate=96000,bits=24,state=2,position_ms=99990,duration_ms=100000)
        s["MEDIA"].update(rate=96000,state=2,codec=2,session=1,seeks=0,frame=9600000)
        s["PCM"]=dict(active=1,empty=0,fallback=0)
        s["QOS"]=dict(active=1,timeouts=0)
        self.assertFalse(audio_ready(s,96000,5))
        new=copy.deepcopy(s)
        new["PLAYER"].update(position_ms=2000,duration_ms=100000)
        new["MEDIA"].update(session=2,frame=192000)
        new["header"]["uptime_us"]+=1000000
        self.assertTrue(audio_ready(new,96000,5))
        self.assertIn("audio session/seek changed",audio_findings(s,new,96000))
        last=copy.deepcopy(new)
        last["MEDIA"]["frame"]+=480000
        last["header"]["uptime_us"]+=5000000
        self.assertEqual(audio_findings(new,last,96000),[])
        last["PCM"]["empty"]=1
        self.assertIn("PCM empty increased",audio_findings(new,last,96000))

    def test_performance_gate(self):
        a=dict(ENV=dict(updates=0,cloud_updates=0),SCENE=dict(person_frames=0,pet_frames=0))
        b=dict(ENV=dict(updates=25,cloud_updates=25),SCENE=dict(person_frames=45,pet_frames=45,live=123,peak=123))
        args=argparse.Namespace(min_env_fps=4,min_actor_fps=8,min_cloud_fps=4,require_perf=False)
        case=dict(findings=[])
        render_findings(case,a,b,5,args)
        self.assertEqual(case["findings"],[])
        args.require_stream=True
        render_findings(case,a,b,5,args)
        self.assertIn("stream cache unavailable or diagnostics missing",case["findings"])
        args.require_stream=False
        args.require_pipeline=True
        case=dict(findings=[])
        render_findings(case,a,b,5,args)
        self.assertIn("SCENE pipeline diagnostics missing",case["findings"])
        self.assertIn("CODEC pipeline diagnostics missing",case["findings"])
        args.require_pipeline=False
        b["ENV"]["cloud_updates"]=1
        render_findings(case,a,b,5,args)
        self.assertIn("cloud update FPS below target",case["findings"])
        b["SCENE"]["person_frames"]=20
        render_findings(case,a,b,5,args)
        self.assertIn("person_frames FPS below target",case["findings"])


if __name__ == "__main__":
    unittest.main()
