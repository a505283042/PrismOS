"""Host tests for explicit S31 PCM stack placement, fallback and join ownership."""
import importlib.util
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("dma", ROOT / "tools/s31_dma_planner.py")
dma = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dma)

class Placement(unittest.TestCase):
    def test_eligibility_and_backend(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            (p/"freertos").mkdir()
            (p/"freertos/idf_additions.h").write_text("")
            (p/"esp_heap_caps.h").write_text("")
            (p/"test.c").write_text(r"""
#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "aster_os.h"
#include "prism_audio_task_policy.h"
#define CONFIG_IDF_TARGET_ESP32S31 1
#define CONFIG_SPIRAM 1
#define CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM 1
#define configSUPPORT_STATIC_ALLOCATION 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define CONFIG_FREERTOS_SMP 0
#define ASTER_S31_AUDIO_TASK_PLACEMENT 1
#define configMAX_PRIORITIES 25
#define portNUM_PROCESSORS 2
#define tskNO_AFFINITY -1
#define pdPASS 1
#define pdTRUE 1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
typedef int BaseType_t;
typedef void *TaskHandle_t;
typedef int *SemaphoreHandle_t;
static jmp_buf escape;
static aster_os_task_fn saved_entry;
static void *saved_arg;
static int calls_caps, calls_dynamic, caps_delete, self_delete, sem_deletes;
static int caps_fail, dynamic_fail, sem_fail, remote_running, waits, ran;
static size_t free_ps=2*1024*1024, large_ps=128*1024;
static int task_token;
static TaskHandle_t token = &task_token;
static uint32_t timeout(uint32_t n) {return n;}
static size_t heap_caps_get_free_size(unsigned caps) {assert(caps==3);return free_ps;}
static size_t heap_caps_get_largest_free_block(unsigned caps) {assert(caps==3);return large_ps;}
static SemaphoreHandle_t xSemaphoreCreateBinary(void) {return sem_fail ? NULL:calloc(1,sizeof(int));}
static int xSemaphoreTake(SemaphoreHandle_t sem,uint32_t t) {(void)t;if(!*sem)return 0;*sem=0;return 1;}
static void xSemaphoreGive(SemaphoreHandle_t sem) {*sem=1;}
static void vSemaphoreDelete(SemaphoreHandle_t sem) {++sem_deletes;free(sem);}
static int uxTaskGetStackHighWaterMark(TaskHandle_t h) {assert(!h);return 10120;}
static BaseType_t xTaskCreatePinnedToCore(aster_os_task_fn fn,const char *name,size_t bytes,void *arg,unsigned pr,TaskHandle_t *out,int core) {
    (void)name;(void)pr;(void)core;assert(bytes>=1024);++calls_dynamic;if(dynamic_fail)return 0;
    saved_entry=fn;saved_arg=arg;*out=token;return pdPASS;
}
static BaseType_t xTaskCreatePinnedToCoreWithCaps(aster_os_task_fn fn,const char *name,size_t bytes,void *arg,unsigned pr,TaskHandle_t *out,int core,unsigned caps) {
    assert(caps==3 && !strcmp(name,"aster_pcm_decode") && bytes==12288);(void)pr;(void)core;
    ++calls_caps;if(caps_fail)return 0;saved_entry=fn;saved_arg=arg;*out=token;return pdPASS;
}
static void vTaskDelete(TaskHandle_t task) {assert(!task);++self_delete;longjmp(escape,1);}
static void vTaskSuspend(TaskHandle_t task) {if(!task)longjmp(escape,1);assert(task==token);}
static TaskHandle_t xTaskGetCurrentTaskHandleForCore(int core) {return core==1 && remote_running ? token:NULL;}
static void vTaskDelay(int ticks) {assert(ticks==1);++waits;remote_running=0;}
static void vTaskDeleteWithCaps(TaskHandle_t task) {assert(task==token && !remote_running);++caps_delete;}
#include "task_memory.inc"
static void work(void *ctx) {assert(ctx==&ran);++ran;}
static void finish(void) {if(!setjmp(escape)) saved_entry(saved_arg);}
int main(void) {
    assert(prism_pcm_stack_eligible("/SD:/music/a.flac",2,96000));
    assert(prism_pcm_stack_eligible("/SD/music/sub/a.flac",2,88200));
    assert(!prism_pcm_stack_eligible("/SD:/music/../a.flac",2,96000));
    assert(!prism_pcm_stack_eligible("/SD:/music//a.flac",2,96000));
    assert(!prism_pcm_stack_eligible("/SD:/music/sub\\a.flac",2,96000));
    assert(!prism_pcm_stack_eligible("/SD:/music/",2,96000));
    assert(!prism_pcm_stack_eligible("/flash/music/a.flac",2,96000));
    assert(!prism_pcm_stack_eligible("/SD:/music/a.wav",1,96000));
    assert(!prism_pcm_stack_eligible("/SD:/music/a.flac",2,44100));
    aster_os_task_t h={0};
    aster_os_task_config_t c={.name="aster_pcm_decode",.stack_bytes=12288,.priority=17,.core=-1,.stack_preference=ASTER_OS_STACK_PSRAM,.measure_stack=true};
    assert(!task_start(&h,&c,work,&ran) && h.stack_actual==ASTER_OS_STACK_PSRAM);
    assert(calls_caps==1 && !calls_dynamic && h.handle);
    assert(task_join(&h,0)==-EAGAIN && h.handle && !caps_delete && !sem_deletes);
    finish();assert(ran==1 && !self_delete);
    remote_running=1;
    assert(!task_join(&h,1000) && !h.handle && h.stack_min_bytes==10120);
    assert(caps_delete==1 && waits==1 && sem_deletes==1);
    free_ps=32*1024;
    assert(!task_start(&h,&c,work,&ran) && h.stack_actual==ASTER_OS_STACK_INTERNAL);
    assert(calls_caps==1 && calls_dynamic==1);
    finish();assert(!task_join(&h,0) && self_delete==1 && h.stack_min_bytes==10120);
    free_ps=2*1024*1024;
    caps_fail=1;
    assert(!task_start(&h,&c,work,&ran) && h.stack_actual==ASTER_OS_STACK_INTERNAL);
    assert(calls_caps==2 && calls_dynamic==2);
    finish();assert(!task_join(&h,0) && caps_delete==1 && self_delete==2);
    caps_fail=0;c.name="aster_media";
    assert(!task_start(&h,&c,work,&ran) && h.stack_actual==ASTER_OS_STACK_INTERNAL);
    assert(calls_caps==2);finish();assert(!task_join(&h,0));
    c.name="aster_pcm_decode";caps_fail=dynamic_fail=1;
    assert(task_start(&h,&c,work,&ran)==-ENOMEM && !h.handle);
    sem_fail=1;assert(task_start(&h,&c,work,&ran)==-ENOMEM && !h.handle);
    return 0;
}
""")
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                            "-I"+str(p),"-I"+str(ROOT/"common/port"),
                            "-I"+str(ROOT/"common/audio"),"-I"+str(ROOT/"contract/include"),
                            "-I"+str(ROOT/"systems/espidf/port"),
                            str(p/"test.c"),"-o",str(p/"test")],check=True)
            subprocess.run([str(p/"test")],check=True)

    def test_report_requires_actual_placement(self):
        phases = [("capture_start",0),("media_task_before",12288),("media_task_after",12288),
                  ("decoder_open_after",0),("i2s_std_after",32768),("output_open_after",96000),
                  ("pcm_stack_psram",12288),("pcm_stack_min",10120),("media_cleanup_after",0),
                  ("media_task_joined",0),("capture_stop",0)]
        def report(rows):
            lines=[f"DMA PLAN BEGIN schema=1 generation=1 count={len(rows)} capacity=128 dropped=0 scratch_bytes=9216"]
            for i,(phase,value) in enumerate(rows):
                metrics=" ".join(f"{key}=100" for key in dma.METRICS)
                lines.append(f"DMA PLAN POINT seq={i} phase={phase} session=1 uptime_us={i*100} capture_us=1 result=0 value={value} {metrics}")
            lines.append(f"DMA PLAN END generation=1 count={len(rows)}")
            return dma.parse(lines,"test",96000,"psram")
        self.assertEqual(report(phases)["result"],"CAPTURED")
        self.assertEqual(report([(a if a!="pcm_stack_psram" else "pcm_stack_internal",b) for a,b in phases])["result"],"REVIEW")
        self.assertEqual(report([(a,512 if a=="pcm_stack_min" else b) for a,b in phases])["result"],"REVIEW")
        self.assertEqual(report([(a,b) for a,b in phases if a!="pcm_stack_min"])["result"],"REVIEW")

if __name__ == "__main__":
    unittest.main()
