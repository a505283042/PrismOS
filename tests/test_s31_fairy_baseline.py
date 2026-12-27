"""Host tests of passive Fairy baseline capture (no serial hardware required)."""
import argparse
import importlib.util
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("baseline", ROOT/"tools/s31_fairy_baseline.py")
baseline = importlib.util.module_from_spec(spec)
spec.loader.exec_module(baseline)


def records(t=1000000, frames=10, theme="fairy", broken=False, schema=1):
    lines=[f"aster:~$ FAIRY BASELINE begin schema={schema} uptime_us={t} capture_us=100"]
    for kind, keys in baseline.KEYS.items():
        for index in (range(2) if kind=="ACTOR" else baseline.SCHEMA_PHASES[schema] if kind=="LATENCY" else (None,)):
            d=dict.fromkeys(keys.split(),0)
            if kind=="THEME":
                d.update(active=theme,ready=int(theme=="fairy"))
            elif kind=="BITMAP":
                d.update(live=622036 if theme=="fairy" else 0,owner_bytes=622036 if theme=="fairy" else 0)
            elif kind=="UI":
                d.update(epoch_us=1,frames=frames,flushes=frames,render_us=frames*1000,flush_us=frames*200,bytes=frames*10000)
            elif kind=="STREAM":
                d.update(reads=frames,read_bytes=frames*1000,max_read=32768)
            elif kind=="ACTOR":
                d.update(slot=index,presented=frames)
            elif kind=="LATENCY":
                d.update(phase=index,count=frames,total_us=frames*(20 if index in baseline.OPEN_PHASES else 100),max_us=200)
            elif kind=="PLAYER":
                d.update(state=2,rate=96000)
            elif kind=="PREFETCH":
                d.update(valid=1,active=1,buffered=65536,capacity=131072)
            lines.append("FAIRY "+kind+" "+" ".join(f"{k}={v}" for k,v in d.items()))
    if broken:
        lines.pop()
    lines.append(f"FAIRY BASELINE end uptime_us={t}")
    return lines


class Baseline(unittest.TestCase):
    def test_stable_scene_capture(self):
        def report(app,worker,ready,layered,live,require_scene=False,require_released=False):
            seq=[]
            for t in (1000000,3000000):
                lines=records(t,10,theme="prism.scene")
                lines=[l.replace("app=0",f"app={app}") if l.startswith("FAIRY THEME ") else l for l in lines]
                lines.insert(-1,f"FAIRY SCENE ready={ready} worker={worker} layered={layered} live={live} peak={live} frames=5 prefetch=2 cache_hits=3 pressure=0 hold_ms=0")
                seq+=lines
            p=baseline.Parser();samples=[s for l in seq if (s:=p.feed(l)) is not None]
            self.assertEqual(len(samples),2);self.assertEqual(samples[0]["SCENE"]["worker"],worker)
            args=argparse.Namespace(label="stable",expect_theme="prism.scene",expect_rate=96000,
                    require_stable_scene=require_scene,require_scene_released=require_released,
                    expect_app="launcher" if require_scene else "foreground")
            return baseline.summarize(samples,p.invalid,args)["result"]
        self.assertEqual(report(0,1,1,1,600000,True),"CAPTURED")
        self.assertEqual(report(0,1,1,0,600000,True),"REVIEW")
        self.assertEqual(report(1,0,0,0,0,False,True),"CAPTURED")
        self.assertEqual(report(1,1,0,1,0,False,True),"REVIEW")

    def test_pcm_optional_record_and_empty_gate(self):
        def capture(t,frames,empty,session=7,active=1):
            seq=records(t,frames)
            seq=[l+" session="+str(session) if l.startswith("FAIRY MEDIA ") else l for l in seq]
            seq.insert(-1,f"FAIRY PCM active={active} capacity=49152 prime=36864 fill={40000 if active else 0} min=32000 empty={empty} empty_max_us=0 fallback=0 live_bytes={397312 if active else 0}")
            return seq
        args=argparse.Namespace(label="pcm",expect_theme="fairy",expect_rate=96000,
                                expect_pcm_buffer_kib=384,max_pcm_empty_events=0)
        def report(seq):
            p=baseline.Parser()
            samples=[s for l in seq if (s:=p.feed(l)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=capture(1000000,10,3)
        good=report(first+capture(3000000,30,3))
        self.assertEqual(good["result"],"CAPTURED")
        self.assertEqual(good["pcm_buffer"]["empty_events_delta"],0)
        self.assertEqual(report(first+capture(3000000,30,4))["result"],"REVIEW")
        self.assertEqual(report(first+capture(3000000,30,3,session=8))["result"],"REVIEW")
        self.assertEqual(report(first+capture(3000000,30,3,active=0))["result"],"REVIEW")
        self.assertEqual(report(first+records(3000000,30))["result"],"REVIEW")

    def test_qos_capture(self):
        def snap(t,frames,active=1,timeouts=0):
            seq=records(t,frames)
            seq.insert(-1,f"FAIRY QOS active={active} mode=0 percent={90 if active else 0} transitions=3 protect=1 warning=1 critical=1 load_waits=0 anim_waits=2 anim_defers=4 timeouts={timeouts}")
            return seq
        args=argparse.Namespace(label="qos",expect_theme="fairy",expect_rate=96000,require_audio_qos=True)
        def report(seq):
            p=baseline.Parser()
            samples=[s for l in seq if (s:=p.feed(l)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=snap(1000000,10)
        self.assertEqual(report(first+snap(3000000,30))["result"],"CAPTURED")
        self.assertEqual(report(first+snap(3000000,30,timeouts=1))["result"],"REVIEW")
        self.assertEqual(report(first+snap(3000000,30,active=0))["result"],"REVIEW")
        self.assertEqual(report(first+records(3000000,30))["result"],"REVIEW")

    def test_adaptive_capture(self):
        def snap(t,frames,mode=1,fps=4,enabled=1,active=1):
            seq=records(t,frames)
            seq.insert(-1,f"FAIRY ADAPT enabled={enabled} active={active} mode={mode} fps0={fps} fps1={fps} changes=2 defers=10 protect_ms=250 hold_ms=0")
            return seq
        args=argparse.Namespace(label="adaptive",expect_theme="fairy",expect_rate=96000,require_adaptive_animation=True)
        def report(seq):
            p=baseline.Parser()
            samples=[s for l in seq if (s:=p.feed(l)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=snap(1000000,10)
        good=report(first+snap(3000000,30))
        self.assertEqual(good["result"],"CAPTURED")
        self.assertEqual(good["adaptive_animation"]["sampled_active_fps"],[[4],[4]])
        self.assertEqual(report(first+snap(3000000,30,fps=7))["result"],"REVIEW")
        self.assertEqual(report(first+snap(3000000,30,mode=2,fps=1))["result"],"REVIEW")
        self.assertEqual(report(first+snap(3000000,30,mode=0,fps=0,enabled=0,active=0))["result"],"REVIEW")
        self.assertEqual(report(first+records(3000000,30))["result"],"REVIEW")

    def test_parser_and_delta(self):
        p=baseline.Parser()
        samples=[]
        for line in records()+records(3000000,30):
            s=p.feed(line)
            if s:
                samples.append(s)
        self.assertEqual(len(samples),2)
        r=baseline.summarize(samples,p.invalid,argparse.Namespace(label="test",expect_theme="fairy",expect_rate=96000))
        self.assertEqual(r["result"],"CAPTURED")
        self.assertEqual(r["intervals"][0]["actor_present_fps"],[10,10])
        self.assertEqual(r["intervals"][0]["ui_render_fps"],10)
        self.assertEqual(r["intervals"][0]["read_io_avg_us"],100)
        self.assertEqual(r["summary"]["sampled_prefetch_min_percent"],50)
        self.assertEqual(baseline.delta32(0xfffffffe,1),3)

    def test_incomplete_and_mismatch(self):
        p=baseline.Parser()
        self.assertFalse(any(p.feed(l) for l in records(broken=True)))
        self.assertEqual(p.invalid,1)
        samples=[]
        for l in records()+records(2000000,20,theme="flux"):
            s=p.feed(l)
            if s:
                samples.append(s)
        r=baseline.summarize(samples,p.invalid,argparse.Namespace(label="test",expect_theme="fairy",expect_rate=44100))
        self.assertEqual(r["result"],"REVIEW")
        self.assertTrue(any("unexpected theme" in x for x in r["findings"]))
        self.assertTrue(any("sample rate" in x for x in r["findings"]))

    def test_split_schema(self):
        args=argparse.Namespace(label="split",expect_theme="fairy",expect_rate=96000,require_split=True)
        def report(lines):
            p=baseline.Parser()
            samples=[s for line in lines if (s:=p.feed(line)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=records(schema=2)
        second=records(3000000,30,schema=2)
        r=report(first+second)
        self.assertEqual(r["result"],"CAPTURED")
        b=r["open_breakdown"]
        self.assertEqual(b["attempts"],20)
        self.assertEqual(b["file_open_attempts"],20)
        self.assertEqual(b["total_us"],2000)
        self.assertAlmostEqual(b["busy_percent"],0.1)
        self.assertEqual(b["phases"]["open_stat"]["avg_us"],20)
        self.assertEqual(b["phases"]["open_stat"]["share_percent"],20)
        for lines in (records()+records(3000000,30), records()+second,
                      first+[l for l in second if "phase=open_stat " not in l],
                      first+[l.replace("total_us=600","total_us=601") if "phase=open_stat " in l else l for l in second],
                      first+[l.replace("count=30","count=29") if "phase=open_lock " in l else l for l in second]):
            r=report(lines)
            self.assertEqual(r["result"],"REVIEW")
            self.assertIsNone(r["open_breakdown"])

    def test_pack_steady_state(self):
        args=argparse.Namespace(label="pack",expect_theme="fairy",expect_rate=96000,require_split=True,require_pack=True)
        def packed(t,frames,legacy=0):
            lines=records(t,frames,schema=2)
            for i,line in enumerate(lines):
                if line.startswith("FAIRY STREAM "):
                    lines[i]=line+f" pack_live=2 pack_opens=2 pack_closes=0 pack_seeks={frames} pack_seek_us={frames*40} pack_seek_max_us=50"
                if any(line.startswith("FAIRY LATENCY phase="+p+" ") for p in ("open",)+baseline.OPEN_PHASES):
                    phase=line.split()[2].split("=")[1]
                    lines[i]=f"FAIRY LATENCY phase={phase} count={legacy} total_us=0 max_us=0"
            return lines
        def report(lines):
            p=baseline.Parser();samples=[s for line in lines if (s:=p.feed(line)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=packed(1000000,10)
        r=report(first+packed(3000000,30))
        self.assertEqual(r["result"],"CAPTURED")
        self.assertEqual(r["pack_breakdown"]["seek_avg_us"],40)
        self.assertEqual(r["open_breakdown"]["attempts"],0)
        self.assertEqual(report(first+packed(3000000,30,legacy=1))["result"],"REVIEW")
        self.assertEqual(report(first+records(3000000,30,schema=2))["result"],"REVIEW")

    def test_sequential_pack_gate_and_chunk(self):
        args=argparse.Namespace(label="sequential",expect_theme="fairy",expect_rate=None,
                                require_pack=True,require_sequential_pack=True,expect_frame_chunk_kib=16)
        def packed(t,frames,seeks,skips,mode=1,chunk=16384,skip_fields=False):
            lines=records(t,frames,schema=2)
            for i,line in enumerate(lines):
                if line.startswith("FAIRY STREAM "):
                    lines[i]=line.replace("max_read=32768","max_read=16384")+f" pack_live=2 pack_opens=2 pack_closes=0 pack_seeks={seeks} pack_seek_us={seeks*40} pack_seek_max_us=50"
                    if not skip_fields:
                        lines[i]+=f" pack_skips={skips} pack_cursor_invalidations=0 pack_sequential={mode} pack_chunk_bytes={chunk}"
                if any(line.startswith("FAIRY LATENCY phase="+p+" ") for p in ("open",)+baseline.OPEN_PHASES):
                    phase=line.split()[2].split("=")[1]
                    lines[i]=f"FAIRY LATENCY phase={phase} count=0 total_us=0 max_us=0"
            return lines
        def report(seq):
            p=baseline.Parser()
            samples=[s for l in seq if (s:=p.feed(l)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=packed(1000000,10,2,8)
        # A long contiguous clip can need zero physical seeks during capture.
        good=report(first+packed(3000000,30,2,28))
        self.assertEqual(good["result"],"CAPTURED")
        self.assertEqual(good["pack_breakdown"]["seeks"],0)
        self.assertEqual(good["pack_breakdown"]["seek_avoided_percent"],100)
        self.assertEqual(good["pack_breakdown"]["position_requests"],20)
        self.assertEqual(report(first+packed(3000000,30,22,8))["result"],"REVIEW")
        self.assertEqual(report(first+packed(3000000,30,3,27,mode=0))["result"],"REVIEW")
        self.assertEqual(report(first+packed(3000000,30,3,27,chunk=8192))["result"],"REVIEW")
        self.assertEqual(report(first+packed(3000000,30,3,27,skip_fields=True))["result"],"REVIEW")

    def test_audio_session_progress(self):
        def snapshot(t,frames,media_frame,session=1,seek=0):
            lines=records(t,frames,schema=2)
            for i,l in enumerate(lines):
                if l.startswith("FAIRY MEDIA "):
                    vals=dict.fromkeys(baseline.AUDIO_FIELDS,0)
                    vals.update(codec=3,session=session,seeks=seek,decode_calls=frames,decode_us=100*frames,
                                write_calls=frames,write_us=200*frames)
                    l=l.replace("state=0","state=2").replace("rate=0","rate=96000").replace("frame=0","frame="+str(media_frame))
                    lines[i]=l+" "+" ".join(f"{k}={v}" for k,v in vals.items())
                if l.startswith("FAIRY PREFETCH "):
                    lines[i]=l+f" generation=1 read_count={frames} read_us={10*frames} read_max_us=20"
            return lines
        args=argparse.Namespace(label="mp3",expect_theme="fairy",expect_rate=96000,expect_codec="mp3",
                                steady_audio=True,max_progress_gap_ms=150,expect_prefetch=True)
        first=snapshot(1000000,10,96000)
        def report(lines):
            p=baseline.Parser();samples=[s for line in lines if (s:=p.feed(line)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        r=report(first+snapshot(3000000,30,288000))
        self.assertEqual(r["result"],"CAPTURED")
        self.assertEqual(r["audio_breakdown"]["progress_gap_ms"],0)
        self.assertEqual(r["audio_breakdown"]["decode"]["avg_us"],100)
        self.assertEqual(r["audio_breakdown"]["prefetch"]["reads"],20)
        for second in (snapshot(3000000,30,250000),snapshot(3000000,30,288000,session=2),
                       snapshot(3000000,30,288000,seek=1)):
            self.assertEqual(report(first+second)["result"],"REVIEW")

    def test_animation_prefetch_required(self):
        def lines(t, queued, hits, late):
            return [l + f" anim_queued={queued} anim_hits={hits} anim_late={late}"
                    if l.startswith("FAIRY STREAM ") else l
                    for l in records(t, 10 if t==1000000 else 30)]
        args=argparse.Namespace(label="animation",expect_theme="fairy",expect_rate=None,
                                require_anim_prefetch=True)
        def report(seq):
            p=baseline.Parser()
            samples=[s for l in seq if (s:=p.feed(l)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=lines(1000000,10,8,1)
        good=report(first+lines(3000000,28,25,2))
        self.assertEqual(good["result"],"CAPTURED")
        self.assertEqual(good["animation_prefetch"],{"anim_queued":18,"anim_hits":17,"anim_late":1})
        self.assertEqual(report(first+lines(3000000,28,8,2))["result"],"REVIEW")
        self.assertEqual(report(records()+records(3000000,30))["result"],"REVIEW")

    def test_native_i2s_profile_capture(self):
        args=argparse.Namespace(label="hires",expect_theme="fairy",expect_rate=96000,
                                expect_i2s_clock="apll",expect_i2s_dma_desc=16,expect_i2s_dma_frames=256)
        def snap(time, desc=16, frames=256, apll=1, present=True, endpoint=1):
            lines=records(time,10)
            for i,l in enumerate(lines):
                if l.startswith("FAIRY MEDIA "):
                    lines[i]=l.replace("rate=0","rate=96000").replace("endpoint=0",f"endpoint={endpoint}")
            if present:
                capacity=desc*frames
                lines.insert(-1,f"FAIRY I2S rate=96000 desc={desc} frames={frames} apll={apll} mclk={256 if apll else 128} prime={capacity*3//4} drain_ms={capacity*1000//96000+2} dma_bytes={capacity*8}")
            return lines
        def report(lines):
            p=baseline.Parser()
            samples=[s for l in lines if (s:=p.feed(l)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        first=snap(1000000)
        good=report(first+snap(3000000))
        self.assertEqual(good["result"],"CAPTURED")
        self.assertEqual(good["i2s_profile"]["dma_bytes"],32768)
        for other in (snap(3000000,8,128),snap(3000000,apll=0),
                      snap(3000000,present=False),snap(3000000,endpoint=0)):
            self.assertEqual(report(first+other)["result"],"REVIEW")
        self.assertEqual(report(first+[l.replace("prime=3072","prime=1") for l in snap(3000000)])["result"],"REVIEW")

    def test_native_i2s_profile_c(self):
        cc=shutil.which("cc")
        if not cc:
            self.skipTest("C compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            p=pathlib.Path(tmp)
            (p/"check.c").write_text("""#include "aster_s31_i2s_profile.h"
#include <assert.h>
int main(void) {
    const unsigned low[] = {32000,44100,48000};
    const unsigned tiers[] = {8,12,16,26};
    for (unsigned i=0; i<3; ++i)
        for (unsigned j=0; j<4; ++j) {
            aster_s31_i2s_profile_t p = aster_s31_i2s_profile(low[i], true, tiers[j]);
            assert(p.rate==low[i] && p.dma_desc==8 && p.dma_frames==128);
            assert(!p.apll && p.mclk_multiple==256 && p.prime_frames==768 && p.dma_bytes==8192);
            assert(p.drain_ms==1024000/low[i]+2);
        }
    for (unsigned i=0;i<4;++i)
        for (unsigned a=0;a<2;++a) {
            aster_s31_i2s_profile_t p=aster_s31_i2s_profile(96000,a,tiers[i]);
            unsigned frames=i?256:128;
            assert(p.rate==96000 && p.apll==!!a && p.mclk_multiple==(a?256:128));
            assert(p.dma_desc==tiers[i] && p.dma_frames==frames);
            assert(p.dma_bytes==tiers[i]*frames*8 && p.prime_frames==tiers[i]*frames*3/4);
            assert(p.drain_ms==tiers[i]*frames*1000/96000+2);
        }
    aster_s31_i2s_profile_t p=aster_s31_i2s_profile(88200,true,16);
    assert(p.apll && p.rate==88200 && p.dma_bytes==32768 && p.drain_ms==48);
    p=aster_s31_i2s_profile(0,true,16);
    assert(!p.rate && !p.dma_bytes && !p.drain_ms);
    return 0;
}
""")
            subprocess.run([cc,"-std=c11","-Wall","-Wextra","-Werror","-I",str(ROOT/"common/audio"),str(p/"check.c"),"-o",str(p/"check")],check=True)
            subprocess.run([str(p/"check")],check=True)

    def test_timing_wrap(self):
        cc=shutil.which("cc")
        if not cc:
            self.skipTest("C compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            p=pathlib.Path(tmp)
            (p/"check.c").write_text('''#include "prism_fairy_diag.h"
#include <assert.h>
int main(void) {
    prism_fairy_latency_t x={0};
    prism_fairy_latency_record(&x, UINT32_MAX-9u, 10);
    prism_fairy_latency_record(&x, 100, 130);
    assert(x.count==2 && x.total_us==50 && x.max_us==30);
    prism_fairy_diag_t d={0};
    prism_fairy_open_record(&d,UINT32_MAX-9u,UINT32_MAX-4u,2,3,8,10,true);
    prism_fairy_open_record(&d,100,101,110,111,111,112,false);
    assert(d.open.count==2 && d.open.total_us==32);
    assert(d.open_lock.total_us==6 && d.open_stat.total_us==16);
    assert(d.open_check.total_us==2 && d.open_io.total_us==5);
    assert(d.open_io.count==1 && d.open_unlock.total_us==3);
    return 0;
}
''')
            subprocess.run([cc,"-std=c11","-Wall","-Wextra","-Werror","-I",str(ROOT/"systems/zephyr/ui/launcher"),str(p/"check.c"),"-o",str(p/"check")],check=True)
            subprocess.run([str(p/"check")],check=True)

    def test_owner_and_build_guard(self):
        s=(ROOT/"systems/espidf/components/aster_ui/ui.c").read_text()
        self.assertIn("atomic_compare_exchange_strong(&fairy_stats_request",s)
        self.assertIn("atomic_exchange(&fairy_stats_request, false)",s)
        worker=s.split("static void fairy_stats_poll(void)",1)[1].split("static void theme_stats_poll(void)",1)[0]
        self.assertIn("aster_audio_prefetch_window(&prefetch)",worker)
        self.assertNotIn("aster_audio_output_stats(",worker)
        self.assertNotIn("perf_reset(",worker)
        self.assertIn("defined(PRISM_FAIRY_EXPERIMENT) && !defined(ASTER_IDF_HOST_TEST) && defined(CONFIG_IDF_TARGET_ESP32S31)",s)


if __name__=="__main__":
    unittest.main()
