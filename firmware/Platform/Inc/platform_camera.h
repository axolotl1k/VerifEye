#ifndef PLATFORM_CAMERA_H
#define PLATFORM_CAMERA_H

#include "ov5640.h"

void platform_camera_power_on(void);
const ov5640_ops_t *platform_camera_get_ops(void);

#endif
