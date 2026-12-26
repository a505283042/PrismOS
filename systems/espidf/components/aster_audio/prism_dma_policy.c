/* SPDX-License-Identifier: MIT */
#include "prism_dma_policy.h"
#include "prism_dma_planner.h"
#include "aster_s31_i2s_profile.h"
#include "esp_heap_caps.h"

bool prism_dma_early_admit(uint32_t rate, size_t stack_bytes)
{
    if (rate < 88200) return false;
    aster_s31_i2s_profile_t p = aster_s31_i2s_profile(rate, ASTER_S31_HIRES_APLL,
                                                        ASTER_S31_HIRES_DMA_DESC);
    multi_heap_info_t h;
    heap_caps_get_info(&h, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    bool allowed = prism_dma_early_budget(h.total_free_bytes,h.largest_free_block,
                                         p.dma_bytes, stack_bytes);
    PRISM_DMA_POINT(allowed ? "dma_early_admit" : "dma_early_legacy", 0, p.dma_bytes);
    return allowed;
}
