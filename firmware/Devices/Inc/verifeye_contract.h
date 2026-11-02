#ifndef VERIFEYE_CONTRACT_H
#define VERIFEYE_CONTRACT_H

#include <stdint.h>

typedef enum {
    VE_OK = 0, VE_BUSY, VE_NOT_READY, VE_INVALID,
    VE_IO_ERROR, VE_TIMEOUT, VE_UNSUPPORTED
} ve_result_t;

/* Only RGB565 is implemented by the first-frame camera service. */
typedef enum {
    VE_PIX_RGB565, VE_PIX_GRAY8, VE_PIX_YUV422, VE_PIX_JPEG
} ve_pixel_format_t;

typedef struct {
    const uint8_t *data;
    uint32_t size_bytes;
    uint32_t stride_bytes;
    uint16_t width;
    uint16_t height;
    ve_pixel_format_t format;
    uint32_t sequence;
    uint64_t captured_at_us;
} ve_frame_t;

#endif
