/* SPDX-License-Identifier: MIT */
#include "prism_dma_planner.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <aster/aster.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define DMA_PLAN_CAPACITY 128u
#define INTERNAL (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define DMA (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT)
#define EXTERNAL (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

typedef struct {
    const char *phase;
    uint64_t start_us, end_us;
    uint32_t session, value;
    int result;
    size_t internal_free, internal_largest, internal_blocks;
    size_t dma_free, dma_largest, dma_blocks;
    size_t psram_free, psram_largest, psram_blocks;
} point_t;

/* No heap work/stdio under the short publication lock. Only the opt-in
 * console command allocates the bounded PSRAM table. Audio paths merely
 * return if tracing is off, or sample heap state at explicit boundaries. */
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
static atomic_uint active_epoch, session_hint;
static uint32_t epoch_sequence, generation;
static point_t *table;
static unsigned count, dropped;
static bool dumping, starting;

void prism_dma_planner_session(uint32_t session)
{
    atomic_store(&session_hint, session);
}

void prism_dma_planner_point(const char *phase, int result, uint32_t value)
{
    uint32_t epoch = atomic_load(&active_epoch);
    if (!epoch) return;
    point_t p = {.phase=phase, .session=atomic_load(&session_hint),
                 .value=value, .result=result,
                 .start_us=(uint64_t)esp_timer_get_time()};
    multi_heap_info_t h;
    heap_caps_get_info(&h, INTERNAL);
    p.internal_free=h.total_free_bytes; p.internal_largest=h.largest_free_block;
    p.internal_blocks=h.allocated_blocks;
    heap_caps_get_info(&h, DMA);
    p.dma_free=h.total_free_bytes; p.dma_largest=h.largest_free_block;
    p.dma_blocks=h.allocated_blocks;
    heap_caps_get_info(&h, EXTERNAL);
    p.psram_free=h.total_free_bytes; p.psram_largest=h.largest_free_block;
    p.psram_blocks=h.allocated_blocks;
    p.end_us=(uint64_t)esp_timer_get_time();
    portENTER_CRITICAL(&guard);
    /* A stop/clear/restart can occur while sampling. Never publish a stale
     * sample into a new capture, nor access a released table. */
    if (atomic_load(&active_epoch)==epoch && table) {
        if (count<DMA_PLAN_CAPACITY) table[count++]=p;
        else if (dropped<UINT32_MAX) dropped++;
    }
    portEXIT_CRITICAL(&guard);
}

static int start(void)
{
    portENTER_CRITICAL(&guard);
    if (table || dumping || starting) {
        portEXIT_CRITICAL(&guard);
        return ASTER_EBUSY;
    }
    starting=true;
    portEXIT_CRITICAL(&guard);
    point_t *p=heap_caps_calloc(DMA_PLAN_CAPACITY,sizeof(*p),EXTERNAL);
    portENTER_CRITICAL(&guard);
    starting=false;
    if (!p) {
        portEXIT_CRITICAL(&guard);
        return ASTER_ENOMEM;
    }
    table=p;
    count=dropped=0;
    if (++epoch_sequence==0) ++epoch_sequence;
    generation=epoch_sequence;
    atomic_store(&active_epoch,generation);
    uint32_t epoch=generation;
    portEXIT_CRITICAL(&guard);
    prism_dma_planner_point("capture_start",0,0);
    printf("DMA PLAN CONTROL state=recording generation=%lu scratch_bytes=%zu\n",
           (unsigned long)epoch,DMA_PLAN_CAPACITY*sizeof(*p));
    return 0;
}

static int stop(void)
{
    if (!atomic_load(&active_epoch)) return ASTER_ESTATE;
    prism_dma_planner_point("capture_stop",0,0);
    portENTER_CRITICAL(&guard);
    atomic_store(&active_epoch,0);
    unsigned n=count, lost=dropped;
    uint32_t epoch=generation;
    portEXIT_CRITICAL(&guard);
    printf("DMA PLAN CONTROL state=stopped generation=%lu count=%u dropped=%u\n",
           (unsigned long)epoch,n,lost);
    return 0;
}

static int clear(void)
{
    portENTER_CRITICAL(&guard);
    if (atomic_load(&active_epoch) || dumping || starting) {
        portEXIT_CRITICAL(&guard);
        return ASTER_EBUSY;
    }
    point_t *old=table;
    table=NULL;
    count=dropped=0;
    portEXIT_CRITICAL(&guard);
    if (old) heap_caps_free(old);
    puts("DMA PLAN CONTROL state=cleared");
    return 0;
}

static int dump(void)
{
    portENTER_CRITICAL(&guard);
    if (!table || atomic_load(&active_epoch) || dumping || starting) {
        portEXIT_CRITICAL(&guard);
        return ASTER_EBUSY;
    }
    dumping=true;
    const point_t *rows=table;
    unsigned n=count, lost=dropped;
    uint32_t epoch=generation;
    portEXIT_CRITICAL(&guard);
    /* Immutable stopped table: no audio-thread printing and no need to
     * hold a lock across serial I/O. Explicit clear releases the scratch. */
    printf("DMA PLAN BEGIN schema=1 generation=%lu count=%u capacity=%u dropped=%u scratch_bytes=%zu\n",
           (unsigned long)epoch,n,DMA_PLAN_CAPACITY,lost,DMA_PLAN_CAPACITY*sizeof(*rows));
    for (unsigned i=0;i<n;i++) {
        const point_t *p=&rows[i];
        printf("DMA PLAN POINT seq=%u phase=%s session=%lu uptime_us=%llu capture_us=%llu "
               "result=%d value=%lu internal_free=%zu internal_largest=%zu internal_blocks=%zu "
               "dma_free=%zu dma_largest=%zu dma_blocks=%zu psram_free=%zu psram_largest=%zu psram_blocks=%zu\n",
               i,p->phase,(unsigned long)p->session,(unsigned long long)p->start_us,
               (unsigned long long)(p->end_us-p->start_us),p->result,(unsigned long)p->value,
               p->internal_free,p->internal_largest,p->internal_blocks,p->dma_free,
               p->dma_largest,p->dma_blocks,p->psram_free,p->psram_largest,p->psram_blocks);
    }
    printf("DMA PLAN END generation=%lu count=%u\n",(unsigned long)epoch,n);
    portENTER_CRITICAL(&guard);
    dumping=false;
    portEXIT_CRITICAL(&guard);
    return 0;
}

int prism_dma_planner_command(int argc,char **argv)
{
    if (argc!=1) return ASTER_EINVAL;
    if (!strcmp(argv[0],"start")) return start();
    if (!strcmp(argv[0],"stop")) return stop();
    if (!strcmp(argv[0],"dump")) return dump();
    if (!strcmp(argv[0],"clear")) return clear();
    if (!strcmp(argv[0],"status")) {
        portENTER_CRITICAL(&guard);
        bool recording=atomic_load(&active_epoch)!=0, retained=table!=NULL;
        unsigned n=count,lost=dropped;
        uint32_t epoch=generation;
        portEXIT_CRITICAL(&guard);
        printf("DMA PLAN CONTROL state=%s generation=%lu count=%u dropped=%u\n",
               recording?"recording":retained?"stopped":"cleared",(unsigned long)epoch,n,lost);
        return 0;
    }
    return ASTER_EINVAL;
}
