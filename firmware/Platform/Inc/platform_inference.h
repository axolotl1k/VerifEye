#ifndef PLATFORM_INFERENCE_H
#define PLATFORM_INFERENCE_H

#include <stdint.h>
#include "verifeye_contract.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { INFERENCE_CLASSES = 16, INFERENCE_CASES = 4, INFERENCE_UNKNOWN_CLASS = UINT8_MAX };
typedef enum {
    INFERENCE_PENDING, INFERENCE_OK, INFERENCE_MODEL_ERROR, INFERENCE_OPERATOR_ERROR,
    INFERENCE_INIT_ERROR, INFERENCE_ARENA_ERROR, INFERENCE_TENSOR_ERROR,
    INFERENCE_INVOKE_ERROR, INFERENCE_CASE_ERROR
} inference_status_t;

typedef struct {
    inference_status_t init, allocation;
    uint32_t arena_used, init_cycles, clock_hz;
    uint8_t icache, dcache, cycle_counter_enabled;
} inference_setup_t;

typedef struct {
    inference_status_t invoke;
    int8_t scores[INFERENCE_CLASSES];
    uint8_t expected_id, predicted_id, max_abs_difference;
    const char *predicted_name;
    uint32_t invoke_cycles;
} inference_case_t;

typedef struct {
    uint32_t frame_sequence;
    uint32_t preprocess_us, invoke_us, total_us;
    int8_t scores[INFERENCE_CLASSES];
    uint16_t peak_score_permille;
    uint8_t class_id;
    const char *class_name;
} inference_result_t;

void platform_inference_publish(void *aligned_report, uint32_t bytes);

void platform_inference_init(inference_setup_t *setup);
void platform_inference_reference(unsigned index, inference_case_t *result);
/* Foreground only. Caller retains ownership of the frame through return.
 * VE_OK can return INFERENCE_UNKNOWN_CLASS for a peak score below 0.30.
 * The score is a model output, not a calibrated probability. */
ve_result_t platform_inference_run(const ve_frame_t *frame, inference_result_t *result);

#ifdef __cplusplus
}
#endif
#endif
