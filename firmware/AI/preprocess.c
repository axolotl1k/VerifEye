#include "backend.h"

enum { FRAME_WIDTH = 320, FRAME_HEIGHT = 240, FRAME_ROW_BYTES = FRAME_WIDTH * 2 };

static uint16_t read_rgb565(const uint8_t *pixel)
{
    return (uint16_t)(pixel[0] | (pixel[1] << 8));
}

static void expand_rgb(uint16_t pixel, uint8_t rgb[3])
{
    const unsigned red = pixel >> 11;
    const unsigned green = (pixel >> 5) & 63U;
    const unsigned blue = pixel & 31U;
    rgb[0] = (red << 3) | (red >> 2);
    rgb[1] = (green << 2) | (green >> 4);
    rgb[2] = (blue << 3) | (blue >> 2);
}

ve_result_t ai_preprocess(const ve_frame_t *frame, int8_t *input)
{
    if (!frame || !frame->data || !input) return VE_INVALID;
    if (frame->format != VE_PIX_RGB565 ||
        frame->width != FRAME_WIDTH || frame->height != FRAME_HEIGHT)
        return VE_UNSUPPORTED;
    if (frame->stride_bytes < FRAME_ROW_BYTES || frame->size_bytes < FRAME_ROW_BYTES ||
        frame->stride_bytes > (frame->size_bytes - FRAME_ROW_BYTES) / (FRAME_HEIGHT - 1))
        return VE_INVALID;

    /* Exact half-pixel coordinates for 320x240 -> 144x112. */
    enum { X_DEN = 18, Y_DEN = 14, DEN = X_DEN * Y_DEN };
    _Static_assert(AI_INPUT_WIDTH == 144 && AI_INPUT_HEIGHT == 112, "Resize ratios changed");
    for (unsigned y = 0; y < AI_INPUT_HEIGHT; ++y) {
        const unsigned src_y = 30U * y + 8U;
        const unsigned fy = src_y % Y_DEN;
        const uint8_t *top = frame->data + (src_y / Y_DEN) * frame->stride_bytes;
        const uint8_t *bottom = top + frame->stride_bytes;
        for (unsigned x = 0; x < AI_INPUT_WIDTH; ++x) {
            const unsigned src_x = 40U * x + 11U;
            const unsigned fx = src_x % X_DEN;
            const unsigned offset = 2U * (src_x / X_DEN);
            uint8_t tl[3], tr[3], bl[3], br[3];
            expand_rgb(read_rgb565(top + offset), tl);
            expand_rgb(read_rgb565(top + offset + 2), tr);
            expand_rgb(read_rgb565(bottom + offset), bl);
            expand_rgb(read_rgb565(bottom + offset + 2), br);
            for (unsigned c = 0; c < 3; ++c) {
                const unsigned upper = tl[c] * (X_DEN - fx) + tr[c] * fx;
                const unsigned lower = bl[c] * (X_DEN - fx) + br[c] * fx;
                const unsigned value = upper * (Y_DEN - fy) + lower * fy;
                const unsigned whole = value / DEN;
                const unsigned rest = value % DEN;
                const unsigned round_up = rest > DEN / 2 || (rest == DEN / 2 && (whole & 1U));
                *input++ = (int8_t)((int)(whole + round_up) + AI_INPUT_ZERO_POINT);
            }
        }
    }
    return VE_OK;
}
