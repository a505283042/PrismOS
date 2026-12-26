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
    bool ready,night,playing,pending;
    uint32_t bytes,live,peak,allocs,frees,mounts,unmounts,errors;
    uint32_t reads,read_bytes,max_read,cancels,presented[PRISM_ACTORS];
    int state[PRISM_ACTORS],frame[PRISM_ACTORS],shown_state[PRISM_ACTORS],shown_frame[PRISM_ACTORS];
    bool paused[PRISM_ACTORS];
    /* Failed operations also count; read_lock excludes file_read itself. */
    prism_fairy_latency_t mount,background,open,read_lock,read_io,close;

} prism_fairy_diag_t;
void prism_fairy_diag(prism_fairy_diag_t *out);
#endif
