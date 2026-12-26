/* SPDX-License-Identifier: MIT */
#ifndef ASTER_AUDIO_IO_QOS_H
#define ASTER_AUDIO_IO_QOS_H
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include "aster_audio_prefetch.h"
#include "aster_audio_qos.h"
#include "aster_resource_scheduler.h"
/* An advisory compressed-byte watermark, not a DMA/PCM guarantee. */
enum { ASTER_AUDIO_QOS_CHUNK = 8192, ASTER_AUDIO_QOS_TIMEOUT_MS = 10000 };
static inline bool aster_audio_io_qos_permit(const aster_audio_prefetch_window_t *w)
{
    return !w->active || w->eof || w->io_error ||
           (w->capacity_bytes && (uint64_t)w->buffered_bytes * 4 >= (uint64_t)w->capacity_bytes * 3);
}
#ifdef PRISM_AUDIO_PRIORITY_LOAD
#include "aster_os.h"
/* Nonblocking check for a caller-owned resumable job. Foreground and
 * background storage consumers must also respect compressed prefetch. */
static inline aster_resource_budget_t aster_resource_io_try(
    aster_resource_kind_t kind, uint32_t requested)
{
    bool storage = kind == ASTER_RESOURCE_FOREGROUND_IO ||
                   kind == ASTER_RESOURCE_BACKGROUND_IO;
    bool compressed_ok = true;
    if (storage) {
        aster_audio_prefetch_window_t w = {0};
        compressed_ok = !aster_audio_prefetch_window(&w) || aster_audio_io_qos_permit(&w);
    }
    /* Preserve the legacy ordering: check PCM after the compressed snapshot. */
    aster_resource_budget_t b = aster_resource_schedule(kind, requested);
    if (storage) {
        b.allowed = b.allowed && compressed_ok;
        if (b.max_read_bytes > ASTER_AUDIO_QOS_CHUNK)
            b.max_read_bytes = ASTER_AUDIO_QOS_CHUNK;
    }
    return b;
}
/* Call outside all file/audio locks; cancellation wins even at high water.
 * Timeout fails the non-audio load instead of starving playback indefinitely. */
static inline bool aster_audio_io_qos_wait(const atomic_bool *cancel)
{
    uint32_t start = aster_os_uptime32();
#ifdef ASTER_S31_AUDIO_QOS
    bool noted=false;
#endif
    for (;;) {
        if (cancel && atomic_load(cancel)) return false;
        if (aster_resource_io_try(ASTER_RESOURCE_FOREGROUND_IO,0).allowed) return true;
#ifdef ASTER_S31_AUDIO_QOS
        if (!noted) { aster_audio_qos_note_wait(ASTER_QOS_LOAD); noted=true; }
#endif
        if (aster_os_uptime32() - start >= ASTER_AUDIO_QOS_TIMEOUT_MS) {
#ifdef ASTER_S31_AUDIO_QOS
            aster_audio_qos_note_timeout();
#endif
            return false;
        }
        aster_os_sleep_ms(5);
    }
}
static inline void aster_audio_io_qos_yield(void)
{
    aster_audio_prefetch_window_t w = {0};
    if (aster_audio_prefetch_window(&w) && w.active && !w.eof)
        aster_os_sleep_ms(1);
}
#endif
#endif
