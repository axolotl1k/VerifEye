#include "photoresistor.h"

#include <stddef.h>

bool photoresistor_init(photoresistor_t *sensor,
                        photoresistor_read_fn read_raw,
                        uint16_t vref_mv)
{
    if (sensor == NULL || read_raw == NULL || vref_mv == 0U)
    {
        return false;
    }

    sensor->read_raw = read_raw;
    sensor->vref_mv = vref_mv;

    return true;
}

bool photoresistor_read(photoresistor_t *sensor,
                        uint16_t *raw,
                        uint16_t *voltage_mv)
{
    if (sensor == NULL || sensor->read_raw == NULL ||
        raw == NULL || voltage_mv == NULL)
    {
        return false;
    }

    uint16_t value;

    if (!sensor->read_raw(&value) || value > 4095U)
    {
        return false;
    }

    *raw = value;
    *voltage_mv = (uint16_t)(
        ((uint32_t)value * sensor->vref_mv + 2047U) / 4095U
    );

    return true;
}