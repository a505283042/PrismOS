/* SPDX-License-Identifier: MIT */
#ifndef ASTER_AUDIO_QOS_H
#define ASTER_AUDIO_QOS_H
#include <stdbool.h>
#include <stdint.h>
enum { ASTER_QOS_NORMAL, ASTER_QOS_PROTECT, ASTER_QOS_WARNING, ASTER_QOS_CRITICAL };
enum { ASTER_QOS_LOAD, ASTER_QOS_ANIMATION };
typedef struct {
    uint32_t active, mode, percent, transitions, protect_entries,
        warning_entries, critical_entries, load_waits, anim_waits,
        anim_defers, wait_timeouts;
} aster_audio_qos_snapshot_t;
/* Immediate worsening, five percentage-point hysteresis on recovery. */
static inline unsigned aster_audio_qos_step(unsigned previous, unsigned percent)
{
    unsigned next = percent < 25 ? ASTER_QOS_CRITICAL :
                    percent < 50 ? ASTER_QOS_WARNING :
                    percent < 75 ? ASTER_QOS_PROTECT : ASTER_QOS_NORMAL;
    if (next >= previous) return next;
    if (previous == ASTER_QOS_CRITICAL && percent < 30) return previous;
    if (previous == ASTER_QOS_WARNING && percent < 55) return previous;
    if (previous == ASTER_QOS_PROTECT && percent < 80) return previous;
    if (percent < 55) return ASTER_QOS_WARNING;
    if (percent < 80) return ASTER_QOS_PROTECT;
    return ASTER_QOS_NORMAL;
}
#ifdef ASTER_S31_AUDIO_QOS
/* Exactly one publisher (media output owner). No lock, allocation or I/O. */
void aster_audio_qos_publish(bool active, uint32_t fill, uint32_t capacity);
void aster_audio_qos_snapshot(aster_audio_qos_snapshot_t *out);
bool aster_audio_qos_permit_kind(unsigned kind);
uint32_t aster_audio_qos_chunk(uint32_t requested);
void aster_audio_qos_note_wait(unsigned kind);
void aster_audio_qos_note_defer(void);
void aster_audio_qos_note_timeout(void);
#endif
#endif
