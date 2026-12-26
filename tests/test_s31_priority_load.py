"""Host-level tests for the priority policy and transition capture; no device."""
import argparse
import importlib.util
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("baseline_tests", ROOT/"tests/test_s31_fairy_baseline.py")
fixture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fixture)
baseline = fixture.baseline

class PriorityLoad(unittest.TestCase):
    def test_watermark_cancel_timeout(self):
        cc=shutil.which("cc")
        if not cc:
            self.skipTest("C compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            p=pathlib.Path(tmp)
            (p/"aster_os.h").write_text(
                "#include <stdint.h>\nuint32_t aster_os_uptime32(void);\nvoid aster_os_sleep_ms(uint32_t);\n")
            (p/"qos.c").write_text("""#define PRISM_AUDIO_PRIORITY_LOAD 1
#include "aster_audio_io_qos.h"
#include <assert.h>
static uint32_t now;
static unsigned sleeps;
static bool recover;
static atomic_bool cancelled;
static aster_audio_prefetch_window_t window;
uint32_t aster_os_uptime32(void){return now;}
void aster_os_sleep_ms(uint32_t ms){
    now+=ms;sleeps++;
    if(recover&&sleeps==2)window.buffered_bytes=75;
}
bool aster_audio_prefetch_window(aster_audio_prefetch_window_t *out){*out=window;return true;}
int main(void){
    assert(aster_audio_io_qos_wait(NULL));
    window.active=true;window.capacity_bytes=100;window.buffered_bytes=74;
    assert(!aster_audio_io_qos_permit(&window));
    window.buffered_bytes=75;assert(aster_audio_io_qos_permit(&window));
    window.buffered_bytes=0;window.eof=true;assert(aster_audio_io_qos_permit(&window));
    window.eof=false;window.io_error=-1;assert(aster_audio_io_qos_permit(&window));
    window.io_error=0;recover=true;sleeps=0;assert(aster_audio_io_qos_wait(NULL)&&sleeps==2);
    atomic_store(&cancelled,true);assert(!aster_audio_io_qos_wait(&cancelled));
    window.buffered_bytes=0;recover=false;now=UINT32_MAX-50;sleeps=0;
    assert(!aster_audio_io_qos_wait(NULL)&&sleeps==2000);
    return 0;
}
""")
            subprocess.run([cc,"-std=c11","-Wall","-Wextra","-Werror","-I",str(p),
                            "-I",str(ROOT/"common/audio"),str(p/"qos.c"),"-o",str(p/"qos")],check=True)
            subprocess.run([str(p/"qos")],check=True)

    def test_transition_capture(self):
        def snap(t, theme, app, switches, pcm, preparing=0):
            lines=fixture.records(t,10,theme=theme,schema=2)
            for i,line in enumerate(lines):
                if line.startswith("FAIRY THEME "):
                    lines[i]=line.replace("app=0",f"app={app}").replace("switches=0",f"switches={switches}")+f" preparing={preparing} prepare_us=100000 commit_us=20000"
                elif line.startswith("FAIRY MEDIA "):
                    vals=dict.fromkeys(baseline.AUDIO_FIELDS,0)
                    vals.update(codec=2,session=1)
                    lines[i]=line.replace("state=0","state=2").replace("rate=0","rate=96000").replace("frame=0",f"frame={pcm}")+" "+" ".join(f"{k}={v}" for k,v in vals.items())
            return lines
        args=argparse.Namespace(label="switch",expect_theme=None,expect_rate=96000,
             min_switches=2,require_app_entry=True,steady_audio=True,max_interval_progress_gap_ms=150)
        def report(lines):
            p=baseline.Parser()
            samples=[s for line in lines if (s:=p.feed(line)) is not None]
            return baseline.summarize(samples,p.invalid,args)
        start=snap(1000000,"flux",0,0,96000,1)
        middle=snap(3000000,"fairy",0,1,288000)
        good=report(start+middle+snap(5000000,"flux",1,2,480000))
        self.assertEqual(good["result"],"CAPTURED",good["findings"])
        self.assertEqual(good["transition_summary"]["theme_switches"],2)
        self.assertEqual(good["transition_summary"]["app_entries_sampled"],1)
        self.assertEqual(good["transition_summary"]["max_abs_interval_progress_gap_ms"],0)
        self.assertEqual(report(start+middle+snap(5000000,"flux",1,2,450000))["result"],"REVIEW")
        self.assertEqual(report(start+middle+snap(5000000,"flux",0,2,480000))["result"],"REVIEW")
        self.assertEqual(report(start+middle+snap(5000000,"flux",1,2,480000,1))["result"],"REVIEW")

    def test_owner_and_commit_guards(self):
        p=ROOT/"systems/zephyr/ui/launcher"
        shell=(p/"ui_shell.c").read_text()
        self.assertLess(shell.index("int preparation = themes[next]->prepare"),shell.index('observe("before_hide")'))
        self.assertIn("if (!preparation) return;", shell)
        fairy=(p/"theme_fairy.c").read_text()
        worker=fairy.split("static void mount_main(void *unused){",1)[1].split("static void fairy_cancel_prepare",1)[0]
        self.assertNotIn("lv_",worker)
        self.assertIn("aster_os_task_join(&mount_worker,0)",fairy)
        v=(p/"prism_scene_view.c").read_text()
        self.assertIn("if(n>ASTER_AUDIO_QOS_CHUNK)n=ASTER_AUDIO_QOS_CHUNK;",v)
        runtime=(ROOT/"systems/espidf/components/aster_runtime/runtime.c").read_text()
        self.assertIn("aster_audio_io_qos_wait(&stop_requested)",runtime)
        self.assertIn("fread(bytes + done, 1, n, file)",runtime)

if __name__=="__main__":
    unittest.main()
