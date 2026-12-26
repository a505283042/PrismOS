/* SPDX-License-Identifier: MIT */
#ifndef PRISM_FRAME_MAILBOX_H
#define PRISM_FRAME_MAILBOX_H
#include <stdatomic.h>
#include <stdbool.h>
/* Single UI producer/consumer, single I/O worker. Payload is immutable
 * from publish until retire; result is readable only after DONE acquire.
 * Cancellation never releases ownership of a buffer. */
enum { PRISM_FRAME_FREE, PRISM_FRAME_QUEUED, PRISM_FRAME_DONE };
typedef struct {
    atomic_uint phase;
    atomic_bool cancelled;
} prism_frame_mailbox_t;
static inline unsigned prism_frame_phase(const prism_frame_mailbox_t *m){
    return atomic_load_explicit(&m->phase,memory_order_acquire);
}
static inline void prism_frame_publish(prism_frame_mailbox_t *m){
    atomic_store_explicit(&m->cancelled,false,memory_order_relaxed);
    atomic_store_explicit(&m->phase,PRISM_FRAME_QUEUED,memory_order_release);
}
static inline bool prism_frame_cancel(prism_frame_mailbox_t *m){
    return !atomic_exchange_explicit(&m->cancelled,true,memory_order_acq_rel);
}
static inline bool prism_frame_cancelled(const prism_frame_mailbox_t *m){
    return atomic_load_explicit(&m->cancelled,memory_order_acquire);
}
static inline void prism_frame_complete(prism_frame_mailbox_t *m){
    atomic_store_explicit(&m->phase,PRISM_FRAME_DONE,memory_order_release);
}
static inline void prism_frame_retire(prism_frame_mailbox_t *m){
    atomic_store_explicit(&m->phase,PRISM_FRAME_FREE,memory_order_release);
}
#endif
