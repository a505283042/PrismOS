"""Host-only acceptance driver checks; fake serial snapshots, no S31 needed."""
import argparse
import sys
import unittest
from pathlib import Path
from unittest.mock import patch
from test_s31_fairy_baseline import records
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
import s31_fairy_auto_switch as auto


def sample(step,theme,empty=0,session=7,stamp=None):
    p=auto.baseline.Parser()
    tick=step if stamp is None else stamp
    lines=records(1000000+tick*2000000,10+tick*20,theme=theme,schema=1)
    for i,l in enumerate(lines):
        if l.startswith("FAIRY THEME "):
            lines[i]=l.replace("switches=0",f"switches={step}")+" preparing=0"
        elif l.startswith("FAIRY PLAYER "):
            lines[i]=l.replace("bits=0","bits=24")
        elif l.startswith("FAIRY MEDIA "):
            vals=dict.fromkeys(auto.baseline.AUDIO_FIELDS,0)
            vals.update(codec=2,session=session)
            lines[i]=l.replace("state=0","state=2").replace("rate=0","rate=96000").replace("endpoint=0","endpoint=1").replace("frame=0",f"frame={192000*tick}")+" "+" ".join(f"{k}={v}" for k,v in vals.items())
    lines.insert(-1,f"FAIRY PCM active=1 capacity=49152 prime=36864 fill=48000 min=40000 empty={empty} empty_max_us=0 fallback=0 live_bytes=397312")
    lines.insert(-1,"FAIRY QOS active=1 mode=0 percent=97 transitions=0 protect=0 warning=0 critical=0 load_waits=0 anim_waits=0 anim_defers=0 timeouts=0")
    return next(s for l in lines if (s:=p.feed(l)) is not None)


class Fake:
    def __init__(self, seq, end=None):
        self.seq=iter(seq);self.started=None;self.ended=None;self.refused=None;self.commands=[];self.end=end
    def send(self,cmd):
        self.commands.append(cmd)
        if "stress" in cmd:
            self.started=int(cmd.split()[-1])
    def snapshot(self,timeout):
        s=next(self.seq)
        if self.started is not None and s["THEME"]["switches"]==2:
            self.ended=self.end or {"reason":"complete","done":2,"target":2}
        return s


class AutoSwitch(unittest.TestCase):
    def setUp(self):
        self.args=argparse.Namespace(cycles=1,interval=2,snapshot_timeout=8,test_timeout=30,rate=96000,bits=24,codec="flac",pcm_kib=384,max_gap_ms=150,no_qos=False,idle=False)

    @patch.object(auto.time,"sleep",lambda _:None)
    def test_complete(self):
        fake=Fake([sample(0,"flux"),sample(1,"fairy"),sample(2,"flux"),sample(2,"flux",stamp=3)])
        samples=[];meta={}
        auto.run_acceptance(fake,self.args,samples,meta)
        self.assertEqual(fake.commands,["aster ui theme stress 2"])
        self.assertEqual(len(samples),4)
        self.assertEqual(meta["requested_switches"],2)
        report=auto.baseline.summarize(samples,0,auto.baseline_args(self.args))
        self.assertEqual(report["result"],"CAPTURED",report["findings"])

    @patch.object(auto.time,"sleep",lambda _:None)
    def test_changed_session_and_empty_fail(self):
        for s in (sample(1,"fairy",empty=1),sample(1,"fairy",session=8)):
            with self.assertRaises(RuntimeError):
                auto.run_acceptance(Fake([sample(0,"flux"),s]),self.args,[],{})

    @patch.object(auto.time,"sleep",lambda _:None)
    def test_firmware_failure(self):
        fake=Fake([sample(0,"flux"),sample(2,"flux")],end={"reason":"unsafe_or_timeout","done":1,"target":2})
        with self.assertRaisesRegex(RuntimeError,"not completed"):
            auto.run_acceptance(fake,self.args,[],{})

if __name__=="__main__":
    unittest.main()
