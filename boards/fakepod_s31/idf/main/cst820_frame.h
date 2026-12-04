/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdint.h>

typedef struct {
    uint32_t x, y;
} cst820_point_t;

/* CST820 report at register 0x00, observed on the S31 panel. The two
 * six-byte contact records start at 0x03 and 0x09. Contact ID is in the
 * upper nibble of each Y-high byte and must remain stable across reordering.
 * Return a slot mask, or -1 for a malformed/incomplete frame. */
static inline int cst820_decode_frame(const uint8_t raw[13], uint32_t width, uint32_t height,
                                      cst820_point_t points[2])
{
    unsigned count = raw[2] & 0x0f;
    if (count > 2)
        return -1;
    if (!count)
        return 0;
    int mask = 0;
    for (unsigned record = 0; record < 2; record++) {
        unsigned base = 3 + 6 * record;
        unsigned event = raw[base] >> 6;
        if (event != 0 && event != 2)
            continue; /* UP or invalid/stale record */
        unsigned slot = raw[base + 2] >> 4;
        uint32_t x = ((uint32_t)(raw[base] & 0x0f) << 8) | raw[base + 1];
        uint32_t y = ((uint32_t)(raw[base + 2] & 0x0f) << 8) | raw[base + 3];
        if (slot >= 2 || (mask & (1 << slot)) || x >= width || y >= height)
            return -1;
        points[slot] = (cst820_point_t){x, y};
        mask |= 1 << slot;
    }
    return (unsigned)__builtin_popcount((unsigned)mask) == count ? mask : -1;
}
