#pragma once

#include <stdint.h>

enum { VIEW_WIDTH = 240, VIEW_HEIGHT = 135, VIEW_STRIP_ROWS = 9 };

// Native RGB565. The top edge is red, the bottom blue, the left green, and the right white.
static inline uint16_t calibration_pixel(unsigned x, unsigned y)
{
    if (y < 3) {
        return 0xf800;
    }
    if (y >= VIEW_HEIGHT - 3) {
        return 0x001f;
    }
    if (x < 3) {
        return 0x07e0;
    }
    if (x >= VIEW_WIDTH - 3) {
        return 0xffff;
    }

    const unsigned center = VIEW_WIDTH / 2;
    const unsigned half_head = (y >= 29 && y < 61) ? y - 29 : 0;
    const int dx = (int)x - (int)center;
    const int half_width = y < 61 ? (int)half_head : 8;
    if (y >= 29 && y < 105 && dx >= -half_width && dx <= half_width) {
        return 0xffe0;
    }
    return 0x2104;
}
