/* SPDX-License-Identifier: MIT */
#ifndef PRISM_FAIRY_DIAG_H
#define PRISM_FAIRY_DIAG_H
#include <stdint.h>
#include <stdbool.h>
#include "prism_actor_runtime.h"
/* Wall-clock microseconds on S31; uint32 clock wrap is intentional.
 * Counters are boot lifetime, no per-frame allocation or logging. */
typedef struct {
    uint32_t count, max_us;
    uint64_t total_us;
} prism_fairy_latency_t;
static inline void prism_fairy_latency_record(prism_fairy_latency_t *p,uint32_t begin,uint32_t end){
    uint32_t elapsed=end-begin;
    p->count++;
    p->total_us+=elapsed;
    if(elapsed>p->max_us)p->max_us=elapsed;
}
/* UI-owner only; counters cumulative since boot, uint32 counters wrap.
 * No guest ABI. Stream counters exclude synchronous mount/background reads. */
typedef struct {
    bool ready,night,playing,pending,preparing;
    uint32_t prepare_us,commit_us,prepare_elapsed_us;
    uint32_t bytes,live,peak,allocs,frees,mounts,unmounts,errors;
    uint32_t reads,read_bytes,max_read,cancels,presented[PRISM_ACTORS];
    int state[PRISM_ACTORS],frame[PRISM_ACTORS],shown_state[PRISM_ACTORS],shown_frame[PRISM_ACTORS];
    bool paused[PRISM_ACTORS];
    /* Failed operations also count; read_lock excludes file_read itself. */
    prism_fairy_latency_t mount,background,open,read_lock,read_io,close;
    /* Exact partition of open, including the original size/type guard.
     * open_io counts only actual file_open attempts; all other subphases
     * count every preparation attempt, including failed stat/validation. */
    prism_fairy_latency_t open_lock,open_stat,open_check,open_io,open_unlock;
    uint32_t pack_live,pack_opens,pack_closes;
    uint32_t pack_skips,pack_cursor_invalidations,pack_chunk_bytes;
    bool pack_sequential;
    uint32_t prefetch_queued,prefetch_hits,prefetch_late;
    prism_fairy_latency_t pack_seek;
    /* Optional adaptive controller: boot lifetime counts, mounted time only. */
    bool adaptive_enabled,adaptive_active;
    uint32_t adaptive_mode,adaptive_fps[PRISM_ACTORS],adaptive_changes,adaptive_defers;
    uint64_t adaptive_protect_ms,adaptive_hold_ms;

} prism_fairy_diag_t;
/* Call after unlocking; no counter updates inside the file critical section.
 * The boundaries are sampled consecutively; failed validation skips open_io. */
static inline void prism_fairy_open_record(prism_fairy_diag_t *d,
    uint32_t begin,uint32_t locked,uint32_t stated,uint32_t checked,
    uint32_t opened,uint32_t end,bool attempted){
    prism_fairy_latency_record(&d->open,begin,end);
    prism_fairy_latency_record(&d->open_lock,begin,locked);
    prism_fairy_latency_record(&d->open_stat,locked,stated);
    prism_fairy_latency_record(&d->open_check,stated,checked);
    if(attempted)prism_fairy_latency_record(&d->open_io,checked,opened);
    prism_fairy_latency_record(&d->open_unlock,opened,end);
}
void prism_fairy_diag(prism_fairy_diag_t *out);
#endif
