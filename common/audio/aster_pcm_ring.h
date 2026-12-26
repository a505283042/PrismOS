/* SPDX-License-Identifier: MIT */
#ifndef ASTER_PCM_RING_H
#define ASTER_PCM_RING_H
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>
/* Single producer/single consumer, stereo S32 frames. Indices wrap at
 * twice capacity: works with non-power-of-two PSRAM allocations. */
typedef struct {
    int32_t *data;
    uint32_t capacity;
    atomic_uint head, tail;
} aster_pcm_ring_t;
static inline void aster_pcm_ring_init(aster_pcm_ring_t *q, int32_t *data, uint32_t n)
{
    q->data = data; q->capacity = n;
    atomic_init(&q->head, 0); atomic_init(&q->tail, 0);
}
static inline uint32_t pcm_distance(const aster_pcm_ring_t *q, uint32_t h, uint32_t t)
{
    return h >= t ? h-t : h+2*q->capacity-t;
}
static inline uint32_t aster_pcm_readable(const aster_pcm_ring_t *q)
{
    return pcm_distance(q, atomic_load_explicit(&q->head, memory_order_acquire),
                        atomic_load_explicit(&q->tail, memory_order_relaxed));
}
static inline uint32_t aster_pcm_writable(const aster_pcm_ring_t *q)
{
    return q->capacity-pcm_distance(q, atomic_load_explicit(&q->head, memory_order_relaxed),
                                  atomic_load_explicit(&q->tail, memory_order_acquire));
}
static inline uint32_t aster_pcm_push(aster_pcm_ring_t *q, const int32_t *src, uint32_t n)
{
    uint32_t h=atomic_load_explicit(&q->head,memory_order_relaxed);
    uint32_t space=aster_pcm_writable(q);
    if(n>space)n=space;
    uint32_t at=h%q->capacity, first=q->capacity-at;
    if(first>n)first=n;
    memcpy(q->data+2*at,src,first*2*sizeof(*src));
    memcpy(q->data,src+2*first,(n-first)*2*sizeof(*src));
    atomic_store_explicit(&q->head,(h+n)%(2*q->capacity),memory_order_release);
    return n;
}
static inline uint32_t aster_pcm_pop(aster_pcm_ring_t *q, int32_t *dst, uint32_t n)
{
    uint32_t t=atomic_load_explicit(&q->tail,memory_order_relaxed);
    uint32_t have=aster_pcm_readable(q);
    if(n>have)n=have;
    uint32_t at=t%q->capacity, first=q->capacity-at;
    if(first>n)first=n;
    memcpy(dst,q->data+2*at,first*2*sizeof(*dst));
    memcpy(dst+2*first,q->data,(n-first)*2*sizeof(*dst));
    atomic_store_explicit(&q->tail,(t+n)%(2*q->capacity),memory_order_release);
    return n;
}
#endif
