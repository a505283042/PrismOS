/* SPDX-License-Identifier: MIT */
#ifndef ASTER_RESOURCE_SCHEDULER_H
#define ASTER_RESOURCE_SCHEDULER_H
#include "aster_audio_qos.h"

/* Cooperative resource admission, not an RTOS priority or a reservation.
 * Audio producer/decoder/output never wait on this interface. All callers
 * must check before each bounded unit of work, outside file/LVGL locks.
 * Mandatory UI input/commit, cancellation and cleanup are not gated. */
typedef enum {
    ASTER_RESOURCE_FOREGROUND_IO,
    ASTER_RESOURCE_ANIMATION_IO,
    ASTER_RESOURCE_OPTIONAL_DECODE,
    ASTER_RESOURCE_OPTIONAL_APP_INIT,
    ASTER_RESOURCE_BACKGROUND_IO,
    ASTER_RESOURCE_KIND_COUNT
} aster_resource_kind_t;

typedef struct {
    bool allowed;
    uint32_t max_read_bytes; /* limit only; never permission by itself */
} aster_resource_budget_t;

/* No waiting, allocation, I/O or platform dependencies.
 * Foreground/animation retain the established PCM policy. Optional CPU
 * work and background I/O wait for normal water while audio is active. */
static inline aster_resource_budget_t aster_resource_policy(
    aster_resource_kind_t kind, bool active, unsigned mode, uint32_t requested)
{
    aster_resource_budget_t b = {false, requested};
    if ((unsigned)kind >= ASTER_RESOURCE_KIND_COUNT) return b;
    if (!active) { b.allowed = true; return b; }
    if (mode != ASTER_QOS_NORMAL && b.max_read_bytes > 8192u)
        b.max_read_bytes = 8192u;
    if (mode == ASTER_QOS_NORMAL) b.allowed = true;
    else if (mode == ASTER_QOS_PROTECT)
        b.allowed = kind == ASTER_RESOURCE_FOREGROUND_IO ||
                    kind == ASTER_RESOURCE_ANIMATION_IO;
    return b;
}

#ifdef ASTER_S31_AUDIO_QOS
/* One coherent PCM snapshot (same publisher as the old QoS gate). */
aster_resource_budget_t aster_resource_schedule(aster_resource_kind_t kind,
                                                uint32_t requested);
#else
static inline aster_resource_budget_t aster_resource_schedule(
    aster_resource_kind_t kind, uint32_t requested)
{
    return aster_resource_policy(kind, false, ASTER_QOS_NORMAL, requested);
}
#endif
#endif
