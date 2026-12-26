/* SPDX-License-Identifier: MIT */
#ifndef ASTER_S31_I2S_PROFILE_H
#define ASTER_S31_I2S_PROFILE_H
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t rate, dma_desc, dma_frames, mclk_multiple, prime_frames, drain_ms, dma_bytes;
    bool apll;
} aster_s31_i2s_profile_t;

/* PCM is always stereo S32 on the physical I2S TX path.
 * These are configured capacities, not measured DMA fill or underruns. */
static inline aster_s31_i2s_profile_t aster_s31_i2s_profile(uint32_t rate,
                                                           bool hires_apll,
                                                           unsigned hires_desc)
{
    aster_s31_i2s_profile_t p = {0};
    if (rate != 32000 && rate != 44100 && rate != 48000 &&
        rate != 88200 && rate != 96000)
        return p;
    p.rate = rate;
    p.dma_desc = 8;
    p.dma_frames = 128;
    p.mclk_multiple = 256;
    if (rate >= 88200) {
        p.apll = hires_apll;
        p.mclk_multiple = hires_apll ? 256 : 128;
        if (hires_desc == 12 || hires_desc == 16 || hires_desc == 26) {
            p.dma_desc = hires_desc;
            p.dma_frames = 256;
        }
    }
    uint32_t capacity = p.dma_desc * p.dma_frames;
    p.prime_frames = capacity * 3 / 4;
    p.drain_ms = capacity * 1000 / rate + 2;
    p.dma_bytes = capacity * 8;
    return p;
}

#ifdef ASTER_S31_HIRES_PROFILE
/* Nonblocking snapshot; zero rate means no successfully opened native TX.
 * Published only after successful hardware initialization. */
aster_s31_i2s_profile_t aster_s31_i2s_profile_snapshot(void);
#endif
#endif
