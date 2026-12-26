"""Host protocol and real profiler C-source tests with a mock ESP-IDF port."""
import importlib.util
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("profiler", ROOT / "tools/s31_memory_profiler.py")
P = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(P)


def snapshot(mode="heap", status="ok", task=None, stamp=100):
    lines = [f"MEMPROF BEGIN schema=1 uptime_us={stamp} mode={mode} heap_us=20 trace=1"]
    for pool in ("internal", "internal_dma", "psram"):
        lines.append(f"MEMPROF HEAP pool={pool} free=10000 minimum=9000 largest=5000 "
                     "allocated=4000 allocated_blocks=10 free_blocks=3 total_blocks=13 largest_permille=500")
    if task:
        lines.append(task)
    lines.append(f"MEMPROF END uptime_us={stamp} status={status} task_count={int(bool(task))} "
                 f"scratch_bytes={200 if task else 0} scan_us={8 if task else 0} player_state=0")
    return lines


def parse(lines):
    parser = P.Parser()
    rows = [r for l in lines if (r := parser.feed(l)) is not None]
    parser.finish()
    return parser, rows


class ProtocolTests(unittest.TestCase):
    def test_heap_and_deltas(self):
        parser, rows = parse(snapshot())
        self.assertEqual(parser.invalid, 0)
        r = P.summarize(rows, 0, "before")
        self.assertEqual(r["result"], "CAPTURED")
        self.assertEqual(r["heaps"]["internal_dma"]["largest_permille_min"], 500)
        parser, rows = parse([l.replace("free=10000", "free=11000") for l in snapshot(stamp=200)])
        n = P.summarize(rows, 0, "after", baseline=r)
        self.assertEqual(n["baseline_delta_bytes"]["internal"]["free_min_bytes"], 1000)

    def test_tasks_and_refusal(self):
        task = "MEMPROF TASK id=5 name_hint=aster_vm state=blocked priority=4 stack_min_bytes=400"
        parser, rows = parse(snapshot("tasks", task=task))
        self.assertEqual(parser.invalid, 0)
        r = P.summarize(rows, 0, "stack")
        self.assertEqual(r["stack_snapshots"][0]["critical_under_512"][0]["id"], 5)
        parser, rows = parse(snapshot("tasks", "audio_busy"))
        self.assertEqual(parser.invalid, 0)
        self.assertEqual(P.summarize(rows, 0, "busy")["result"], "REVIEW")

    def test_invalid_and_truncated(self):
        cases = [
            snapshot()[:-1],
            [l for l in snapshot() if "pool=psram" not in l],
            [l.replace("MEMPROF END uptime_us=100", "MEMPROF END uptime_us=101") for l in snapshot()],
            snapshot("tasks"),
            snapshot("heap", task="MEMPROF TASK id=1 name_hint=- state=ready priority=1 stack_min_bytes=99"),
            [l.replace("largest=5000", "largest=11000") for l in snapshot()],
            [l.replace("free=10000", "free=10000 free=9000") for l in snapshot()],
        ]
        for lines in cases:
            parser, rows = parse(lines)
            self.assertGreater(parser.invalid, 0, lines)
            self.assertEqual(P.summarize(rows, parser.invalid, "bad")["result"], "INCOMPLETE")

    def test_numeric_custom_hint(self):
        task = "MEMPROF TASK id=2 name_hint=123 state=ready priority=4 stack_min_bytes=1500"
        parser, rows = parse(snapshot("tasks", task=task))
        self.assertEqual(parser.invalid, 0)
        self.assertEqual(rows[0]["tasks"][0]["name_hint"], "123")


@unittest.skipUnless(shutil.which("cc"), "requires a host C compiler")
class FirmwareMockTests(unittest.TestCase):
    def test_real_source(self):
        base = ROOT / "systems/espidf/components/aster_ui"
        with tempfile.TemporaryDirectory() as directory:
            d = Path(directory)
            headers = {
                "aster/aster.h": """#define ASTER_EINVAL (-22)
#define ASTER_EBUSY (-16)
#define ASTER_ESTATE (-5)
#define ASTER_ENOMEM (-12)
""",
                "aster_player_service.h": """#include <stdint.h>
#define ASTER_PLAYER_IDLE 0u
#define ASTER_PLAYER_PLAYING 2u
#define ASTER_PLAYER_ENDED 4u
#define ASTER_PLAYER_ERROR 5u
typedef struct { uint32_t size, version, state; } aster_player_info_t;
int aster_player_service_available(void);
int aster_player_service_info(aster_player_info_t *);
""",
                "esp_heap_caps.h": """#include <stddef.h>
#include <stdint.h>
#define MALLOC_CAP_INTERNAL 1u
#define MALLOC_CAP_DMA 2u
#define MALLOC_CAP_8BIT 4u
#define MALLOC_CAP_SPIRAM 8u
typedef struct { size_t total_free_bytes, total_allocated_bytes, largest_free_block,
    minimum_free_bytes, allocated_blocks, free_blocks, total_blocks; } multi_heap_info_t;
void heap_caps_get_info(multi_heap_info_t *, uint32_t);
void *heap_caps_calloc(size_t, size_t, uint32_t);
void heap_caps_free(void *);
""",
                "esp_timer.h": """#include <stdint.h>
int64_t esp_timer_get_time(void);
""",
                "freertos/FreeRTOS.h": """#ifndef configUSE_TRACE_FACILITY
#define configUSE_TRACE_FACILITY 1
#endif
#define INCLUDE_xTaskGetHandle 1
#define configMAX_TASK_NAME_LEN 16
typedef unsigned UBaseType_t;
typedef void *TaskHandle_t;
""",
                "freertos/task.h": """typedef enum {eRunning, eReady, eBlocked, eSuspended, eDeleted, eInvalid} eTaskState;
typedef struct { TaskHandle_t xHandle; const char *pcTaskName; UBaseType_t xTaskNumber;
    eTaskState eCurrentState; UBaseType_t uxCurrentPriority; unsigned usStackHighWaterMark; } TaskStatus_t;
TaskHandle_t xTaskGetHandle(const char *);
UBaseType_t uxTaskGetNumberOfTasks(void);
UBaseType_t uxTaskGetSystemState(TaskStatus_t *, UBaseType_t, void *);
""",
            }
            for p, data in headers.items():
                f = d / p
                f.parent.mkdir(parents=True, exist_ok=True)
                f.write_text(data)
            harness = d / "harness.c"
            harness.write_text(r"""
#include "prism_memory_profiler.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "aster_player_service.h"
#include "esp_timer.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static int allocated, scans, fail, player, race, refuse_alloc;
int aster_player_service_available(void) {return 1;}
int aster_player_service_info(aster_player_info_t *p) {p->state=player; return 0;}
int64_t esp_timer_get_time(void) {static int64_t us; return ++us;}
void heap_caps_get_info(multi_heap_info_t *p,uint32_t caps) {
    (void)caps; *p=(multi_heap_info_t){10000,4000,5000,9000,10,3,13};
}
void *heap_caps_calloc(size_t n,size_t size,uint32_t caps) {
    assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if (fail || (refuse_alloc && n>1)) return NULL;
    allocated++; return calloc(n,size);
}
void heap_caps_free(void *p) {assert(p); allocated--; free(p);}
TaskHandle_t xTaskGetHandle(const char *s) {
    return !strcmp(s,"aster_vm")?(void *)1:NULL;
}
UBaseType_t uxTaskGetNumberOfTasks(void) {return 2;}
UBaseType_t uxTaskGetSystemState(TaskStatus_t *p,UBaseType_t n,void *runtime) {
    (void)runtime; assert(n>=2); scans++;
    if (race) return 0;
    /* Poison the task-name pointer; profiler must not dereference it. */
    p[0]=(TaskStatus_t){(void *)1,(const char *)1,3,eBlocked,4,1200};
    p[1]=(TaskStatus_t){(void *)2,(const char *)1,9,eReady,1,300};
    return 2;
}
int main(void) {
    char *heap[]={"heap"}, *tasks[]={"tasks"}, *live[]={"tasks-live"};
    assert(!prism_memory_profiler_command(1,heap));
    assert(allocated==0 && scans==0);
#if configUSE_TRACE_FACILITY
    player=ASTER_PLAYER_PLAYING;
    assert(prism_memory_profiler_command(1,tasks)<0 && scans==0 && allocated==0);
    assert(!prism_memory_profiler_command(1,live) && scans==1 && allocated==0);
    player=ASTER_PLAYER_IDLE;
    assert(!prism_memory_profiler_command(1,tasks) && scans==2 && allocated==0);
    refuse_alloc=1;
    assert(prism_memory_profiler_command(1,tasks)<0 && scans==2 && allocated==0);
    refuse_alloc=0; race=1;
    assert(prism_memory_profiler_command(1,tasks)<0 && scans==3 && allocated==0);
    race=0; fail=1;
    assert(prism_memory_profiler_command(1,tasks)<0 && scans==3 && allocated==0);
#else
    (void)live;
    assert(prism_memory_profiler_command(1,tasks)<0 && scans==0 && allocated==0);
#endif
    /* Trace off by default: no lifecycle heap calls or output. */
    prism_app_memory_begin();
    prism_app_memory_trace("before_ui_before_app");
    prism_app_memory_trace("after_ui_after_app_request");
    prism_app_memory_remounted();
    char *on[]={"lifecycle","on"}, *off[]={"lifecycle","off"};
    assert(!prism_memory_profiler_command(2,on));
    prism_app_memory_begin();
    prism_app_memory_trace("before_ui_before_app");
    prism_app_memory_trace("after_ui_before_app");
    prism_app_memory_result(0);
    prism_app_memory_trace("before_ui_after_app");
    prism_app_memory_trace("after_ui_after_app_request");
    /* An immediate handoff must close the old cycle as skipped, then
     * start the successor. Toggling off mid-cycle still completes it. */
    prism_app_memory_begin();
    prism_app_memory_trace("before_ui_before_app");
    prism_app_memory_trace("after_ui_before_app");
    assert(!prism_memory_profiler_command(2,off));
    prism_app_memory_result(0);
    prism_app_memory_trace("before_ui_after_app");
    prism_app_memory_trace("after_ui_after_app_request");
    prism_app_memory_remounted();
    prism_app_memory_remounted();
    prism_app_memory_begin();
    prism_app_memory_trace("before_ui_before_app");
    assert(allocated==0);
    return 0;
}
""")
            for trace in (0, 1):
                exe = d / f"test{trace}"
                subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                                f"-DconfigUSE_TRACE_FACILITY={trace}", "-I", str(d),
                                "-I", str(base), str(base / "prism_memory_profiler.c"),
                                str(harness), "-o", str(exe)], check=True)
                log = subprocess.check_output([str(exe)], text=True)
                parser, rows = parse(log.splitlines())
                self.assertEqual(parser.invalid, 0)
                self.assertTrue(rows)
                phases = [line for line in log.splitlines() if line.startswith("APP MEM phase=")]
                self.assertEqual(len(phases), 10)
                self.assertIn("phase=remount_skipped cycle=2", phases[4])
                self.assertIn("phase=after_first_idle_pump cycle=3", phases[-1])
                self.assertNotIn("cycle=1 ", "\n".join(phases))
                self.assertNotIn("cycle=4 ", "\n".join(phases))
                if trace:
                    self.assertEqual([r["end"]["status"] for r in rows],
                                     ["ok", "audio_busy", "ok", "ok", "no_psram",
                                      "task_count_changed", "audio_busy"])
                    self.assertEqual(rows[2]["tasks"][0]["name_hint"], "aster_vm")
                    self.assertEqual(rows[2]["tasks"][1]["name_hint"], "-")
                else:
                    self.assertEqual(rows[-1]["end"]["status"], "trace_disabled")


if __name__ == "__main__":
    unittest.main()
