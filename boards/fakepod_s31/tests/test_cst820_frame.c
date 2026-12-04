/* SPDX-License-Identifier: MIT */
#include "../idf/main/cst820_frame.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    cst820_point_t points[2] = {0};
    const uint8_t two[13] = {0, 0, 2, 0x80, 0x1d, 0x00, 0x63, 0, 0,
                             0x81, 0xb9, 0x10, 0x6e};
    assert(cst820_decode_frame(two, 460, 460, points) == 3);
    assert(points[0].x == 29 && points[0].y == 99);
    assert(points[1].x == 441 && points[1].y == 110);

    const uint8_t one_released[13] = {0, 0, 1, 0x41, 0x3c, 0x00, 0xad, 0, 0,
                                      0x80, 0x7b, 0x10, 0xa1};
    assert(cst820_decode_frame(one_released, 460, 460, points) == 2);
    assert(points[1].x == 123 && points[1].y == 161);

    const uint8_t one_repacked[13] = {0, 0, 1, 0x80, 0x7b, 0x10, 0xa1, 0, 0,
                                      0xff, 0xff, 0xff, 0xff};
    assert(cst820_decode_frame(one_repacked, 460, 460, points) == 2);

    uint8_t invalid[13];
    memcpy(invalid, two, sizeof(invalid));
    invalid[2] = 15;
    assert(cst820_decode_frame(invalid, 460, 460, points) < 0);
    memcpy(invalid, two, sizeof(invalid));
    invalid[11] = 0;
    assert(cst820_decode_frame(invalid, 460, 460, points) < 0); /* duplicate ID */
    memcpy(invalid, two, sizeof(invalid));
    invalid[10] = 0xcc;
    assert(cst820_decode_frame(invalid, 460, 460, points) < 0); /* x > 459 */
    memcpy(invalid, two, sizeof(invalid));
    invalid[2] = 1;
    assert(cst820_decode_frame(invalid, 460, 460, points) < 0); /* count mismatch */
    invalid[2] = 0;
    assert(cst820_decode_frame(invalid, 460, 460, points) == 0);
    return 0;
}
