/* SPDX-License-Identifier: MIT */
#include "aster_audio_qos.h"
#include <stdatomic.h>
/* Packed state: active bit 8, percent bits 0..6, mode bits 9..10.
 * One coherent snapshot for decisions; counters are boot lifetime. */
static atomic_uint window, transitions, protect_entries, warning_entries,
    critical_entries, load_waits, anim_waits, anim_defers, wait_timeouts;
void aster_audio_qos_publish(bool active, uint32_t fill, uint32_t capacity)
{
    unsigned old = atomic_load_explicit(&window, memory_order_relaxed);
    unsigned previous = (old >> 9) & 3u;
    unsigned percent = active && capacity ?
        (unsigned)((uint64_t)(fill > capacity ? capacity : fill)*100u/capacity) : 0;
    active = active && capacity;
    unsigned mode = active ? aster_audio_qos_step(previous,percent) : ASTER_QOS_NORMAL;
    if (mode != previous) {
        atomic_fetch_add(&transitions,1);
        if (mode == ASTER_QOS_PROTECT) atomic_fetch_add(&protect_entries,1);
        if (mode == ASTER_QOS_WARNING) atomic_fetch_add(&warning_entries,1);
        if (mode == ASTER_QOS_CRITICAL) atomic_fetch_add(&critical_entries,1);
    }
    atomic_store_explicit(&window,percent | ((unsigned)active << 8) | (mode << 9),memory_order_release);
}
bool aster_audio_qos_permit_kind(unsigned kind)
{
    unsigned word = atomic_load_explicit(&window,memory_order_acquire);
    unsigned mode = (word >> 9) & 3u;
    /* Both worker classes yield at warning/critical. Protect uses smaller chunks. */
    (void)kind;
    return !(word & 256u) || mode < ASTER_QOS_WARNING;
}
uint32_t aster_audio_qos_chunk(uint32_t requested)
{
    unsigned word = atomic_load_explicit(&window,memory_order_acquire);
    return (word & 256u) && ((word >> 9) & 3u) != ASTER_QOS_NORMAL && requested > 8192 ? 8192 : requested;
}
void aster_audio_qos_note_wait(unsigned kind)
{
    atomic_fetch_add(kind == ASTER_QOS_ANIMATION ? &anim_waits : &load_waits,1);
}
void aster_audio_qos_note_defer(void) { atomic_fetch_add(&anim_defers,1); }
void aster_audio_qos_note_timeout(void) { atomic_fetch_add(&wait_timeouts,1); }
void aster_audio_qos_snapshot(aster_audio_qos_snapshot_t *out)
{
    unsigned word = atomic_load_explicit(&window,memory_order_acquire);
    *out = (aster_audio_qos_snapshot_t){
        .active=(word>>8)&1u, .mode=(word>>9)&3u, .percent=word&127u,
        .transitions=atomic_load(&transitions), .protect_entries=atomic_load(&protect_entries),
        .warning_entries=atomic_load(&warning_entries), .critical_entries=atomic_load(&critical_entries),
        .load_waits=atomic_load(&load_waits), .anim_waits=atomic_load(&anim_waits),
        .anim_defers=atomic_load(&anim_defers), .wait_timeouts=atomic_load(&wait_timeouts)};
}
