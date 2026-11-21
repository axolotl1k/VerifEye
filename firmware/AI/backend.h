#ifndef VERIFEYE_AI_BACKEND_H
#define VERIFEYE_AI_BACKEND_H

#include "platform_inference.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    AI_INPUT_WIDTH = 144, AI_INPUT_HEIGHT = 112, AI_INPUT_CHANNELS = 3,
    AI_INPUT_BYTES = AI_INPUT_WIDTH * AI_INPUT_HEIGHT * AI_INPUT_CHANNELS,
    AI_INPUT_ZERO_POINT = -128, AI_OUTPUT_ZERO_POINT = -128
};
#define AI_OUTPUT_SCALE 0.003921562805771828f
typedef struct {
    const int8_t *input;
    const int8_t *expected;
    uint8_t class_id;
} ai_reference_t;

extern const uint8_t ai_model[];
extern const char *const ai_labels[INFERENCE_CLASSES];
extern const ai_reference_t ai_references[INFERENCE_CASES];

void ai_initialize(inference_setup_t *setup);
int8_t *ai_input(void);
const int8_t *ai_output(void);
inference_status_t ai_invoke(void);
ve_result_t ai_preprocess(const ve_frame_t *frame, int8_t *input);

#ifdef __cplusplus
}
#endif
#endif
