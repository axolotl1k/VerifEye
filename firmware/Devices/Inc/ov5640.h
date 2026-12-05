#ifndef DEVICES_OV5640_H
#define DEVICES_OV5640_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define OV5640_SCCB_ADDR_7BIT      (0x3CU)
#define OV5640_REG_CHIP_ID_HIGH     (0x300AU)
#define OV5640_REG_CHIP_ID_LOW      (0x300BU)
#define OV5640_CHIP_ID              (0x5640U)

typedef bool (*ov5640_write_reg_fn)(uint16_t reg, uint8_t val);
typedef bool (*ov5640_read_reg_fn)(uint16_t reg, uint8_t *val);
typedef void (*ov5640_delay_ms_fn)(uint32_t ms);

typedef struct {
    ov5640_write_reg_fn write_reg;
    ov5640_read_reg_fn  read_reg;
    ov5640_delay_ms_fn  delay_ms;
} ov5640_ops_t;

typedef enum {
    OV5640_ERROR_NONE = 0, OV5640_ERROR_ARGUMENT, OV5640_ERROR_READ,
    OV5640_ERROR_WRITE, OV5640_ERROR_VERIFY, OV5640_ERROR_CHIP_ID
} ov5640_error_t;

typedef struct {
    ov5640_error_t error;
    uint16_t reg;
    uint16_t chip_id;
    uint8_t expected;
    uint8_t observed;
} ov5640_diagnostic_t;

typedef struct {
    ov5640_ops_t ops;
    ov5640_diagnostic_t diagnostic;
    bool configured;
} ov5640_t;

bool ov5640_init(ov5640_t *dev, const ov5640_ops_t *ops);
bool ov5640_read_id(ov5640_t *dev, uint16_t *id);

typedef enum {
    OV5640_CONFIG_WRITE, OV5640_CONFIG_VERIFY, OV5640_CONFIG_ID_HIGH,
    OV5640_CONFIG_ID_LOW, OV5640_CONFIG_DELAY
} ov5640_config_kind_t;

typedef struct {
    ov5640_config_kind_t kind;
    uint16_t reg;
    uint8_t value;
} ov5640_config_step_t;

bool ov5640_config_step(size_t index, bool color_bars, ov5640_config_step_t *step);
bool ov5640_config_result(ov5640_t *dev, const ov5640_config_step_t *step,
                          bool completed, uint8_t observed);

/* Blocking foreground configuration; color_bars=false selects the scene.
 * Module oscillator: 24 MHz. 320x240, 640 byte stride, RGB565 little endian:
 * first byte G[2:0]:B[4:0], second byte R[4:0]:G[5:3].
 * ST DVP polarity profile 0x4740=0x22; board-verified DCMI HS is HIGH. */
bool ov5640_configure_rgb565_320x240(ov5640_t *dev, bool color_bars);
bool ov5640_set_color_bars(ov5640_t *dev, bool enabled);

#endif
