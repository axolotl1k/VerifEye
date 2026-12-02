#ifndef CAMERA_WORK_H
#define CAMERA_WORK_H

#include <stdbool.h>
#include "platform_inference.h"

void camera_work_init(void (*wake)(void));
bool camera_work_step(void);
bool camera_work_active(void);

ve_result_t camera_work_capture(void);
ve_result_t camera_work_get_frame(ve_frame_t *frame);
ve_result_t camera_work_infer(uint32_t sequence, inference_result_t *result);
ve_result_t camera_work_release(uint32_t sequence);
ve_result_t camera_work_recover(void);

#endif
