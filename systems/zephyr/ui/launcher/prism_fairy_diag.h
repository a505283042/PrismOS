/* SPDX-License-Identifier: MIT */
#ifndef PRISM_FAIRY_DIAG_H
#define PRISM_FAIRY_DIAG_H
#include <stdint.h>
#include <stdbool.h>
#include "prism_actor_runtime.h"
/* UI-owner only; counters cumulative since boot, uint32 counters wrap.
 * No guest ABI. Stream counters exclude synchronous mount/background reads. */
typedef struct {
    bool ready,night,playing,pending;
    uint32_t bytes,live,peak,allocs,frees,mounts,unmounts,errors;
    uint32_t reads,read_bytes,max_read,cancels,presented[PRISM_ACTORS];
    int state[PRISM_ACTORS],frame[PRISM_ACTORS],shown_state[PRISM_ACTORS],shown_frame[PRISM_ACTORS];
    bool paused[PRISM_ACTORS];
} prism_fairy_diag_t;
void prism_fairy_diag(prism_fairy_diag_t *out);
#endif
