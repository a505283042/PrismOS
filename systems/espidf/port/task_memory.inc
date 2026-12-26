/* SPDX-License-Identifier: MIT
 * Included by os.c after timeout(). Task creation remains dynamic by default.
 * The explicit static WithCaps API is experimental for a single SD decoder.
 */
#include <string.h>
#if defined(ASTER_S31_AUDIO_TASK_PLACEMENT) && defined(CONFIG_IDF_TARGET_ESP32S31) && \
    CONFIG_SPIRAM && CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM && \
    configSUPPORT_STATIC_ALLOCATION == 1 && !CONFIG_FREERTOS_SMP
#define PRISM_PCM_CAPS_STACK 1
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#endif

struct task_record {
    SemaphoreHandle_t done;
    aster_os_task_fn entry;
    void *context;
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
    bool measure;
    uint32_t stack_min;
#endif
#ifdef PRISM_PCM_CAPS_STACK
    TaskHandle_t caps_task;
#endif
};

static void task_finished(struct task_record *r)
{
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
#if INCLUDE_uxTaskGetStackHighWaterMark == 1
    if (r->measure)
        r->stack_min = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
#endif
#endif
    xSemaphoreGive(r->done);
    /* No record access after give: join may release it immediately. */
}

static void task_run(void *arg)
{
    struct task_record *r = arg;
    r->entry(r->context);
    task_finished(r);
    vTaskDelete(NULL);
}

#ifdef PRISM_PCM_CAPS_STACK
static void task_run_caps(void *arg)
{
    struct task_record *r = arg;
    r->entry(r->context);
    task_finished(r);
    /* No self-deletion of a WithCaps task, no temporary cleanup task.
     * Only the owner may reclaim it after entry has returned. */
    for (;;) vTaskSuspend(NULL);
}

static bool caps_budget(const aster_os_task_config_t *cfg)
{
    const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    const size_t reserve = 512u * 1024u;
    if (cfg->stack_preference != ASTER_OS_STACK_PSRAM || !cfg->name ||
        strcmp(cfg->name, "aster_pcm_decode") != 0) return false;
    return heap_caps_get_free_size(caps) >= reserve + cfg->stack_bytes &&
           heap_caps_get_largest_free_block(caps) >= cfg->stack_bytes + 256u;
}

static void caps_reap(TaskHandle_t task)
{
    /* Older IDF 6.1 snapshots do not wait for a cross-core removal before
     * freeing the static stack. Explicitly suspend, wait until neither core
     * is executing it, then use the matching WithCaps deletion API.
     * Completion has already been signalled; no live user work is killed. */
    vTaskSuspend(task);
    for (;;) {
        bool running = false;
        for (int core = 0; core < portNUM_PROCESSORS; ++core)
            if (xTaskGetCurrentTaskHandleForCore(core) == task) running = true;
        if (!running) break;
        vTaskDelay(1);
    }
    vTaskDeleteWithCaps(task);
}
#endif

static int task_start(aster_os_task_t *out, const aster_os_task_config_t *config,
                      aster_os_task_fn entry, void *context)
{
    if (!out || out->handle || !config || !entry || config->stack_bytes < 1024 ||
        config->stack_bytes > 65536 || config->priority >= configMAX_PRIORITIES ||
        config->core < -1 || config->core >= portNUM_PROCESSORS)
        return -EINVAL;
    out->stack_actual = ASTER_OS_STACK_INTERNAL;
    out->stack_min_bytes = UINT32_MAX;
    struct task_record *r = calloc(1, sizeof(*r));
    if (!r)
        return -ENOMEM;
    r->done = xSemaphoreCreateBinary();
    if (!r->done) {
        free(r);
        return -ENOMEM;
    }
    r->entry = entry;
    r->context = context;
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
    r->measure = config->measure_stack;
    r->stack_min = UINT32_MAX;
#endif
    TaskHandle_t task;
    const char *name = config->name ? config->name : "aster-port";
    const unsigned priority = configMAX_PRIORITIES - 1 - config->priority;
    const int core = config->core < 0 ? tskNO_AFFINITY : config->core;
#ifdef PRISM_PCM_CAPS_STACK
    if (caps_budget(config) &&
        xTaskCreatePinnedToCoreWithCaps(task_run_caps, name, config->stack_bytes,
                                       r, priority, &task, core,
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
        r->caps_task = task;
        out->stack_actual = ASTER_OS_STACK_PSRAM;
        out->handle = r;
        return 0;
    }
#endif
    BaseType_t result = xTaskCreatePinnedToCore(task_run, name, config->stack_bytes,
                                                r, priority, &task, core);
    if (result != pdPASS) {
        vSemaphoreDelete(r->done);
        free(r);
        return -ENOMEM;
    }
    out->handle = r;
    return 0;
}

static int task_join(aster_os_task_t *out, uint32_t ms)
{
    if (!out || !out->handle)
        return -EINVAL;
    struct task_record *r = out->handle;
    if (xSemaphoreTake(r->done, timeout(ms)) != pdTRUE)
        return -EAGAIN;
#ifdef PRISM_PCM_CAPS_STACK
    if (r->caps_task) caps_reap(r->caps_task);
#endif
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
    out->stack_min_bytes = r->stack_min;
#endif
    vSemaphoreDelete(r->done);
    free(r);
    out->handle = NULL;
    return 0;
}
