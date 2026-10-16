#ifndef DEVICES_OV5640_H
#define DEVICES_OV5640_H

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

typedef struct {
    ov5640_ops_t ops;
} ov5640_t;

bool ov5640_init(ov5640_t *dev, const ov5640_ops_t *ops);
bool ov5640_read_id(ov5640_t *dev, uint16_t *id);
bool ov5640_configure_qvga_rgb565(ov5640_t *dev);

#endif
