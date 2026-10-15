#ifndef PHOTORESISTOR_H
#define PHOTORESISTOR_H

#include <stdbool.h>
#include <stdint.h>

typedef bool (*photoresistor_read_fn)(uint16_t *raw);

typedef struct
{
    photoresistor_read_fn read_raw;
    uint16_t vref_mv;
} photoresistor_t;

bool photoresistor_init(photoresistor_t *sensor,
                        photoresistor_read_fn read_raw,
                        uint16_t vref_mv);

bool photoresistor_read(photoresistor_t *sensor,
                        uint16_t *raw,
                        uint16_t *voltage_mv);

#endif