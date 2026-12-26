/* SPDX-License-Identifier: MIT */
#ifndef PRISM_DMA_POLICY_H
#define PRISM_DMA_POLICY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* DMA is a capability pool overlapping internal RAM, not a separate bank.
 * These are conservative advisory budgets, not reservations. Avoid arithmetic
 * overflow and preserve normal audio opening when the early order is denied. */
#define PRISM_DMA_DRIVER_MARGIN (4u * 1024u)
#define PRISM_DMA_BACKGROUND_FLOOR (24u * 1024u)
#define PRISM_DMA_OPTIONAL_FREE_FLOOR (48u * 1024u)
#define PRISM_DMA_OPTIONAL_LARGEST_FLOOR (16u * 1024u)

static inline bool prism_dma_early_budget(size_t free_bytes, size_t largest,
                                          size_t payload, size_t stack)
{
    if (!payload || !stack || largest > free_bytes) return false;
    /* Largest-block rule is intentionally conservative: leave room for the new
     * task even if driver allocations all come from the largest free region. */
    if (largest < PRISM_DMA_DRIVER_MARGIN ||
        payload > largest - PRISM_DMA_DRIVER_MARGIN ||
        stack > largest - PRISM_DMA_DRIVER_MARGIN - payload) return false;
    return free_bytes - PRISM_DMA_DRIVER_MARGIN - payload - stack >=
           PRISM_DMA_BACKGROUND_FLOOR;
}
static inline bool prism_dma_optional_budget(size_t free_bytes, size_t largest)
{
    return largest <= free_bytes && free_bytes >= PRISM_DMA_OPTIONAL_FREE_FLOOR &&
           largest >= PRISM_DMA_OPTIONAL_LARGEST_FLOOR;
}
#ifdef ASTER_S31_DMA_AWARE_ALLOC
bool prism_dma_early_admit(uint32_t rate, size_t stack_bytes);
#endif
#endif
