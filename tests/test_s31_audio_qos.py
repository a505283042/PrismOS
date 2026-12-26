"""Host test of PCM QoS hysteresis, atomic publication and worker admission."""
import subprocess
import tempfile
import unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

class AudioQoS(unittest.TestCase):
    def test_policy_and_cancellable_load(self):
        with tempfile.TemporaryDirectory() as td:
            p=Path(td)
            (p/"aster_os.h").write_text("#include <stdint.h>\nuint32_t aster_os_uptime32(void);\nvoid aster_os_sleep_ms(uint32_t);\n")
            (p/"qos.c").write_text(r"""
#include "aster_audio_io_qos.h"
#include <assert.h>
static uint32_t now;
static bool recover;
static atomic_bool cancelled;
static aster_audio_prefetch_window_t compressed;
uint32_t aster_os_uptime32(void){return now;}
void aster_os_sleep_ms(uint32_t ms){now+=ms;if(recover)aster_audio_qos_publish(true,90,100);}
bool aster_audio_prefetch_window(aster_audio_prefetch_window_t *out){*out=compressed;return true;}
static unsigned mode(void){aster_audio_qos_snapshot_t s;aster_audio_qos_snapshot(&s);return s.mode;}
int main(void){
    aster_audio_qos_snapshot_t s;
    assert(mode()==ASTER_QOS_NORMAL);
    assert(aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION));
    aster_audio_qos_publish(true,74,100);assert(mode()==ASTER_QOS_PROTECT);
    assert(aster_audio_qos_chunk(32768)==8192);
    aster_audio_qos_publish(true,79,100);assert(mode()==ASTER_QOS_PROTECT);
    aster_audio_qos_publish(true,80,100);assert(mode()==ASTER_QOS_NORMAL);
    assert(aster_audio_qos_chunk(32768)==32768);
    aster_audio_qos_publish(true,49,100);assert(mode()==ASTER_QOS_WARNING);
    assert(!aster_audio_qos_permit_kind(ASTER_QOS_LOAD));
    aster_audio_qos_publish(true,54,100);assert(mode()==ASTER_QOS_WARNING);
    aster_audio_qos_publish(true,24,100);assert(mode()==ASTER_QOS_CRITICAL);
    aster_audio_qos_publish(true,29,100);assert(mode()==ASTER_QOS_CRITICAL);
    aster_audio_qos_publish(true,30,100);assert(mode()==ASTER_QOS_WARNING);
    aster_audio_qos_publish(true,55,100);assert(mode()==ASTER_QOS_PROTECT);
    aster_audio_qos_publish(true,0,100);
    recover=true;assert(aster_audio_io_qos_wait(NULL));assert(mode()==ASTER_QOS_NORMAL);
    aster_audio_qos_publish(true,0,100);recover=false;
    atomic_store(&cancelled,true);assert(!aster_audio_io_qos_wait(&cancelled));
    atomic_store(&cancelled,false);now=UINT32_MAX-50;
    assert(!aster_audio_io_qos_wait(NULL));
    aster_audio_qos_note_wait(ASTER_QOS_ANIMATION);aster_audio_qos_note_defer();
    aster_audio_qos_snapshot(&s);assert(s.wait_timeouts==1 && s.load_waits==2 && s.anim_waits==1 && s.anim_defers==1);
    aster_audio_qos_publish(false,0,0);assert(mode()==ASTER_QOS_NORMAL);
    aster_audio_qos_snapshot(&s);assert(!s.active&&!s.percent);
    compressed.active=true;compressed.capacity_bytes=100;compressed.buffered_bytes=74;
    assert(!aster_audio_io_qos_wait(NULL)); /* old compressed gate still works */
    compressed.eof=true;assert(aster_audio_io_qos_wait(NULL));
    return 0;
}""")
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-DASTER_S31_AUDIO_QOS=1",
                "-DPRISM_AUDIO_PRIORITY_LOAD=1","-I",str(p),"-I",str(ROOT/"common/audio"),
                str(p/"qos.c"),str(ROOT/"common/audio/aster_audio_qos.c"),"-o",str(p/"qos")],check=True)
            subprocess.run([str(p/"qos")],check=True)

if __name__=="__main__":
    unittest.main()
