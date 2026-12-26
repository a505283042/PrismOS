"""Host acceptance for the common resource-admission contract."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

SOURCE = r"""
#include "aster_audio_io_qos.h"
#include <assert.h>
static aster_audio_prefetch_window_t compressed;
static unsigned snapshots;
uint32_t aster_os_uptime32(void){return 0;}
void aster_os_sleep_ms(uint32_t ms){(void)ms;assert(0);}
bool aster_audio_prefetch_window(aster_audio_prefetch_window_t *out){
    ++snapshots;*out=compressed;return true;
}
int main(void){
    for(unsigned kind=0;kind<ASTER_RESOURCE_KIND_COUNT;++kind){
        for(unsigned mode=0;mode<4;++mode){
            aster_resource_budget_t b=aster_resource_policy(kind,false,mode,32768);
            assert(b.allowed && b.max_read_bytes==32768);
            b=aster_resource_policy(kind,true,mode,32768);
            assert(b.allowed==(mode==0 || (mode==1 && kind<2)));
            assert(b.max_read_bytes==(mode==0?32768:8192));
            assert(aster_resource_policy(kind,true,mode,2048).max_read_bytes==2048);
        }
    }
    assert(!aster_resource_policy(ASTER_RESOURCE_KIND_COUNT,false,0,1).allowed);
    compressed.active=true;compressed.capacity_bytes=100;compressed.buffered_bytes=74;
    assert(!aster_resource_io_try(ASTER_RESOURCE_FOREGROUND_IO,32768).allowed);
    assert(!aster_resource_io_try(ASTER_RESOURCE_BACKGROUND_IO,32768).allowed);
    assert(snapshots==2);
    assert(aster_resource_io_try(ASTER_RESOURCE_ANIMATION_IO,32768).allowed);
    assert(snapshots==2);
    compressed.buffered_bytes=75;
    assert(aster_resource_io_try(ASTER_RESOURCE_FOREGROUND_IO,32768).max_read_bytes==8192);
    assert(aster_resource_io_try(ASTER_RESOURCE_BACKGROUND_IO,32768).allowed);
#ifdef ASTER_S31_AUDIO_QOS
    aster_audio_qos_publish(true,74,100);
    assert(aster_resource_io_try(ASTER_RESOURCE_FOREGROUND_IO,32768).allowed);
    assert(!aster_resource_io_try(ASTER_RESOURCE_BACKGROUND_IO,32768).allowed);
    assert(!aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_DECODE,0).allowed);
    assert(!aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_APP_INIT,0).allowed);
    aster_audio_qos_publish(true,79,100);
    assert(!aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_DECODE,0).allowed);
    aster_audio_qos_publish(true,80,100);
    assert(aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_DECODE,0).allowed);
    aster_audio_qos_publish(true,49,100);
    assert(!aster_resource_io_try(ASTER_RESOURCE_FOREGROUND_IO,32768).allowed);
    assert(!aster_resource_schedule(ASTER_RESOURCE_ANIMATION_IO,0).allowed);
    aster_audio_qos_publish(true,0,100);
    assert(!aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_APP_INIT,0).allowed);
    aster_audio_qos_publish(false,0,0);
    assert(aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_APP_INIT,0).allowed);
#endif
    return 0;
}"""

class ResourceScheduler(unittest.TestCase):
    def test_enabled_and_disabled_pcm_qos(self):
        for enabled in (False, True):
            with self.subTest(enabled=enabled), tempfile.TemporaryDirectory() as td:
                p = Path(td)
                (p / "aster_os.h").write_text("#include <stdint.h>\nuint32_t aster_os_uptime32(void);\nvoid aster_os_sleep_ms(uint32_t);\n")
                (p / "test.c").write_text(SOURCE)
                args = ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-DPRISM_AUDIO_PRIORITY_LOAD=1", "-I", str(p),
                        "-I", str(ROOT / "common/audio"), str(p / "test.c")]
                if enabled:
                    args += ["-DASTER_S31_AUDIO_QOS=1",
                             str(ROOT / "common/audio/aster_audio_qos.c")]
                subprocess.run(args + ["-o", str(p / "test")], check=True)
                subprocess.run([str(p / "test")], check=True)

if __name__ == "__main__":
    unittest.main()
