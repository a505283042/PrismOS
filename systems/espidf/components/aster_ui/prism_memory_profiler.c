/* SPDX-License-Identifier: MIT */
#include "prism_memory_profiler.h"
#include "aster_player_service.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <aster/aster.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>

#define PROF_MAX_TASKS 128u
#define PROF_TASK_SLACK 8u
static atomic_bool busy;
static atomic_bool lifecycle_enabled;
/* Only the APP/UI owner accesses these fields. No heap storage is retained. */
static uint32_t lifecycle_cycle;
static bool lifecycle_capture, lifecycle_pending;


static const struct {
    const char *name;
    uint32_t caps;
} pools[] = {
    {"internal", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT},
    {"internal_dma", MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT},
    {"psram", MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT},
};

static void print_heap(const char *name, const multi_heap_info_t *h)
{
    /* Largest/free is a contiguity indicator, not a true fragmentation
     * percentage: multiple eligible heap regions may never coalesce. */
    unsigned ratio = h->total_free_bytes ?
        (unsigned)((uint64_t)h->largest_free_block * 1000u / h->total_free_bytes) : 0;
    printf("MEMPROF HEAP pool=%s free=%zu minimum=%zu largest=%zu allocated=%zu "
           "allocated_blocks=%zu free_blocks=%zu total_blocks=%zu largest_permille=%u\n",
           name, h->total_free_bytes, h->minimum_free_bytes, h->largest_free_block,
           h->total_allocated_bytes, h->allocated_blocks, h->free_blocks,
           h->total_blocks, ratio);
}

/* One structured line per existing lifecycle phase. Disabled by default;
 * it replaces the old unconditional APP heap trace only on S31. The first
 * idle pump does not guarantee an asynchronous Fairy mount has completed. */
static void lifecycle_emit(const char *phase)
{
    if (!lifecycle_capture) return;
    multi_heap_info_t in = {0}, dma = {0}, ext = {0};
    uint64_t now = (uint64_t)esp_timer_get_time();
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    heap_caps_get_info(&ext, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    printf("APP MEM phase=%s cycle=%lu uptime_us=%llu internal_free=%zu "
           "internal_largest=%zu internal_blocks=%zu dma_free=%zu dma_largest=%zu "
           "psram_free=%zu psram_largest=%zu psram_blocks=%zu\n",
           phase, (unsigned long)lifecycle_cycle, (unsigned long long)now,
           in.total_free_bytes, in.largest_free_block, in.allocated_blocks,
           dma.total_free_bytes, dma.largest_free_block,
           ext.total_free_bytes, ext.largest_free_block, ext.allocated_blocks);
}

void prism_app_memory_begin(void)
{
    /* Immediate APP handoff may skip launcher idle entirely. Do not
     * accidentally attribute the next APP's remount to the previous one. */
    if (lifecycle_pending) lifecycle_emit("remount_skipped");
    lifecycle_pending = false;
    if (++lifecycle_cycle == 0) ++lifecycle_cycle;
    lifecycle_capture = atomic_load(&lifecycle_enabled);
}

void prism_app_memory_trace(const char *phase)
{
    lifecycle_emit(phase);
    if (lifecycle_capture && !strcmp(phase, "after_ui_after_app_request"))
        lifecycle_pending = true;
}

void prism_app_memory_result(int result)
{
    if (lifecycle_capture)
        printf("APP MEM RESULT cycle=%lu result=%d\n",
               (unsigned long)lifecycle_cycle, result);
}

void prism_app_memory_remounted(void)
{
    if (!lifecycle_pending) return;
    lifecycle_emit("after_first_idle_pump");
    lifecycle_pending = false;
    lifecycle_capture = false;
}

#if configUSE_TRACE_FACILITY == 1
/* TaskStatus_t.pcTaskName points into a TCB that may be deleted on the
 * other core after enumeration. Never dereference it. Resolve a bounded
 * list of known names through the kernel before and after the snapshot;
 * equal handles are only name hints, never ownership or lifetime proof.
 * All tasks are reported by task number even if no hint is available.
 */
static const char *const known_names[] = {
    "aster_vm", "aster_vm_guard", "aster_media", "aster_pcm_decode",
    "hifi_preload", "hifi_autoplay", "prism_frames", "prism_mount",
    "aster_pixels0", "prism_cover", "aster_wifi", "main", "IDLE0", "IDLE1", "Tmr Svc",
    "esp_timer", "ipc0", "ipc1", "wifi", "tiT", "BTC_TASK", "BTU_TASK",
};
#define PROF_NAMES (sizeof(known_names) / sizeof(known_names[0]))
static TaskHandle_t find_name(const char *name)
{
#if INCLUDE_xTaskGetHandle == 1
    char short_name[configMAX_TASK_NAME_LEN];
    size_t n = strlen(name);
    if (n >= sizeof(short_name))
        n = sizeof(short_name) - 1;
    memcpy(short_name, name, n);
    short_name[n] = '\0';
    return xTaskGetHandle(short_name);
#else
    (void)name;
    return NULL;
#endif
}
static const char *state_name(eTaskState state)
{
    switch (state) {
    case eRunning: return "running";
    case eReady: return "ready";
    case eBlocked: return "blocked";
    case eSuspended: return "suspended";
    case eDeleted: return "deleted";
    default: return "unknown";
    }
}

static bool valid_hint(const char *s)
{
    size_t n = strlen(s);
    if (!n || n >= configMAX_TASK_NAME_LEN) return false;
    for (size_t i = 0; i < n; ++i)
        if (!((s[i] >= 'a' && s[i] <= 'z') ||
              (s[i] >= 'A' && s[i] <= 'Z') ||
              (s[i] >= '0' && s[i] <= '9') || s[i] == '_' ||
              s[i] == '-' || s[i] == '.')) return false;
    return true;
}

static int player_state(unsigned *state)
{
    *state = UINT32_MAX;
    if (!aster_player_service_available()) return ASTER_ESTATE;
    aster_player_info_t *info = heap_caps_calloc(1, sizeof(*info),
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!info) return ASTER_ENOMEM;
    info->size = sizeof(*info);
    info->version = 1;
    int rc = aster_player_service_info(info);
    if (!rc) *state = info->state;
    heap_caps_free(info);
    return rc;
}

static bool player_idle(unsigned state)
{
    /* Fail closed, including paused, opening/stopping and unknown states. */
    /* ENDED can immediately trigger the global automatic-next worker. */
    return state == ASTER_PLAYER_IDLE;
}

/* Called only on explicit request. uxTaskGetSystemState is diagnostic-only:
 * it scans stack fill patterns and temporarily holds scheduler locks.
 * No call runs on the UI owner, audio worker or periodic timer. */
static const char *print_tasks(bool live, const char *extra, unsigned *count,
                               size_t *scratch, uint64_t *scan_us, unsigned *player)
{
    if (!live && (player_state(player) || !player_idle(*player)))
        return "audio_busy";
    if (live) (void)player_state(player);
    UBaseType_t observed = uxTaskGetNumberOfTasks();
    if (!observed || observed > PROF_MAX_TASKS) return "task_limit";
    UBaseType_t cap = observed + PROF_TASK_SLACK;
    if (cap > PROF_MAX_TASKS) cap = PROF_MAX_TASKS;
    *scratch = (size_t)cap * sizeof(TaskStatus_t);
    TaskStatus_t *rows = heap_caps_calloc(cap, sizeof(*rows),
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rows) return "no_psram";
    TaskHandle_t hints[PROF_NAMES];
    for (size_t i = 0; i < PROF_NAMES; ++i) hints[i] = find_name(known_names[i]);
    TaskHandle_t extra_handle = extra ? find_name(extra) : NULL;
    /* Check again immediately before the scan; a concurrent external play
     * request can still race the check. The live mode is explicitly opt-in. */
    if (!live && (player_state(player) || !player_idle(*player))) {
        heap_caps_free(rows);
        return "audio_busy";
    }
    uint64_t start = (uint64_t)esp_timer_get_time();
    UBaseType_t n = uxTaskGetSystemState(rows, cap, NULL);
    *scan_us = (uint64_t)esp_timer_get_time() - start;
    if (!n || n > cap) {
        heap_caps_free(rows);
        return "task_count_changed";
    }
    for (size_t i = 0; i < PROF_NAMES; ++i)
        if (hints[i] && hints[i] != find_name(known_names[i])) hints[i] = NULL;
    if (extra_handle && extra_handle != find_name(extra)) extra_handle = NULL;
    for (UBaseType_t i = 0; i < n; ++i) {
        const TaskStatus_t *t = &rows[i];
        const char *hint = "-";
        if (extra_handle && extra_handle == t->xHandle) hint = extra;
        else for (size_t k = 0; k < PROF_NAMES; ++k) {
            if (hints[k] && hints[k] == t->xHandle) {
                hint = known_names[k];
                break;
            }
        }
        /* The only known hint containing a space is normalized for the
         * key=value wire format. No task/stack addresses leave the device. */
        if (!strcmp(hint, "Tmr Svc")) hint = "Tmr_Svc";
        printf("MEMPROF TASK id=%lu name_hint=%s state=%s priority=%lu stack_min_bytes=%lu\n",
               (unsigned long)t->xTaskNumber, hint, state_name(t->eCurrentState),
               (unsigned long)t->uxCurrentPriority,
               (unsigned long)t->usStackHighWaterMark);
    }
    *count = (unsigned)n;
    heap_caps_free(rows);
    return "ok";
}
#endif

int prism_memory_profiler_command(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[0], "lifecycle")) {
        if (strcmp(argv[1], "on") && strcmp(argv[1], "off")) return ASTER_EINVAL;
        bool enabled = !strcmp(argv[1], "on");
        atomic_store(&lifecycle_enabled, enabled);
        printf("APP MEM TRACE enabled=%u\n", (unsigned)enabled);
        return 0;
    }
    bool heap_only = argc == 1 && !strcmp(argv[0], "heap");
    bool tasks = argc >= 1 && argc <= 2 && !strcmp(argv[0], "tasks");
    bool live = argc >= 1 && argc <= 2 && !strcmp(argv[0], "tasks-live");
    if (!heap_only && !tasks && !live) return ASTER_EINVAL;
#if configUSE_TRACE_FACILITY == 1
    if (argc == 2 && !valid_hint(argv[1])) return ASTER_EINVAL;
#else
    if (argc == 2) return ASTER_EINVAL;
#endif
    bool expected = false;
    if (!atomic_compare_exchange_strong(&busy, &expected, true)) return ASTER_EBUSY;

    uint64_t stamp = (uint64_t)esp_timer_get_time();
    multi_heap_info_t heap[sizeof(pools) / sizeof(pools[0])];
    memset(heap, 0, sizeof(heap));
    for (size_t i = 0; i < sizeof(pools) / sizeof(pools[0]); ++i)
        heap_caps_get_info(&heap[i], pools[i].caps);
    uint64_t heap_us = (uint64_t)esp_timer_get_time() - stamp;
    printf("MEMPROF BEGIN schema=1 uptime_us=%llu mode=%s heap_us=%llu trace=%u\n",
           (unsigned long long)stamp, heap_only ? "heap" : live ? "tasks_live" : "tasks",
           (unsigned long long)heap_us, (unsigned)(configUSE_TRACE_FACILITY == 1));
    for (size_t i = 0; i < sizeof(pools) / sizeof(pools[0]); ++i)
        print_heap(pools[i].name, &heap[i]);
    unsigned count = 0, player = UINT32_MAX;
    size_t scratch = 0;
    uint64_t scan_us = 0;
    const char *status = "ok";
    if (!heap_only) {
#if configUSE_TRACE_FACILITY == 1
        status = print_tasks(live, argc == 2 ? argv[1] : NULL,
                             &count, &scratch, &scan_us, &player);
#else
        status = "trace_disabled";
#endif
    }
    printf("MEMPROF END uptime_us=%llu status=%s task_count=%u scratch_bytes=%zu "
           "scan_us=%llu player_state=%u\n", (unsigned long long)stamp, status,
           count, scratch, (unsigned long long)scan_us, player);
    atomic_store(&busy, false);
    return !strcmp(status, "ok") ? 0 : ASTER_EBUSY;
}
