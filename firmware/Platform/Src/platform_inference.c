#if INFERENCE_DIAGNOSTIC || INFERENCE_LIVE
#include "platform_inference.h"
#include "../../AI/backend.h"
#include "stm32f7xx.h"
#include <string.h>

static inference_setup_t runtime_setup;

static unsigned top_class(const int8_t *scores)
{
    unsigned top = 0;
    for (unsigned i = 1; i < INFERENCE_CLASSES; ++i)
        if (scores[i] > scores[top]) top = i;
    return top;
}

#if INFERENCE_DIAGNOSTIC
void platform_inference_publish(void *aligned_report, uint32_t bytes)
{
    /* Make the completed report visible to ST-LINK outside the timed interval. */
    if ((SCB->CCR & SCB_CCR_DC_Msk) != 0U)
        SCB_CleanDCache_by_Addr(aligned_report, (int32_t)bytes);
}
#endif

void platform_inference_init(inference_setup_t *setup)
{
    if (runtime_setup.init != INFERENCE_PENDING) {
        *setup = runtime_setup;
        return;
    }
    *setup = (inference_setup_t){0};
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
    setup->clock_hz = SystemCoreClock;
    setup->cycle_counter_enabled = (DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) != 0;
    uint32_t ccr = SCB->CCR;
    setup->icache = (ccr & SCB_CCR_IC_Msk) != 0;
    setup->dcache = (ccr & SCB_CCR_DC_Msk) != 0;
    uint32_t start = DWT->CYCCNT;
    ai_initialize(setup);
    setup->init_cycles = DWT->CYCCNT - start;
    runtime_setup = *setup;
}

#if INFERENCE_DIAGNOSTIC
void platform_inference_reference(unsigned index, inference_case_t *result)
{
    if (index >= INFERENCE_CASES || !ai_input()) {
        result->invoke = INFERENCE_CASE_ERROR;
        return;
    }
    const ai_reference_t *ref = &ai_references[index];
    result->expected_id = ref->class_id;
    memcpy(ai_input(), ref->input, AI_INPUT_BYTES);
    uint32_t start = DWT->CYCCNT;
    result->invoke = ai_invoke();
    result->invoke_cycles = DWT->CYCCNT - start;
    if (result->invoke != INFERENCE_OK) return;

    memcpy(result->scores, ai_output(), sizeof(result->scores));
    const unsigned top = top_class(result->scores);
    unsigned max_diff = 0;
    for (unsigned i = 0; i < INFERENCE_CLASSES; ++i) {
        int delta = result->scores[i] - ref->expected[i];
        unsigned diff = (unsigned)(delta < 0 ? -delta : delta);
        if (diff > max_diff) max_diff = diff;
    }
    result->predicted_id = (uint8_t)top;
    result->predicted_name = ai_labels[top];
    result->max_abs_difference = (uint8_t)max_diff;
}
#endif

#if INFERENCE_LIVE
/* At scale ~1/255, 77 is the first quantized score at or above 0.30. */
enum { MIN_MARKER_PEAK = 77 };

static uint32_t elapsed_us(uint32_t cycles)
{
    if (!runtime_setup.cycle_counter_enabled || runtime_setup.clock_hz == 0)
        return 0;
    return (uint32_t)((uint64_t)cycles * 1000000U / runtime_setup.clock_hz);
}

ve_result_t platform_inference_run(const ve_frame_t *frame, inference_result_t *result)
{
    if (!result) return VE_INVALID;
    *result = (inference_result_t){0};
    if (!frame) return VE_INVALID;
    result->frame_sequence = frame->sequence;
    if (runtime_setup.allocation != INFERENCE_OK) return VE_NOT_READY;

    const uint32_t start = DWT->CYCCNT;
    const ve_result_t prepared = ai_preprocess(frame, ai_input());
    const uint32_t ready = DWT->CYCCNT;
    if (prepared != VE_OK) return prepared;
    const inference_status_t invoked = ai_invoke();
    const uint32_t finished = DWT->CYCCNT;
    if (invoked != INFERENCE_OK) return VE_IO_ERROR;

    memcpy(result->scores, ai_output(), sizeof(result->scores));
    const unsigned top = top_class(result->scores);
    const unsigned peak = (unsigned)((int)result->scores[top] - AI_OUTPUT_ZERO_POINT);
    result->peak_score_permille = (uint16_t)((peak * 1000U + 127U) / 255U);
    if (peak < MIN_MARKER_PEAK) {
        result->class_id = INFERENCE_UNKNOWN_CLASS;
        result->class_name = "UNKNOWN";
    } else {
        result->class_id = (uint8_t)top;
        result->class_name = ai_labels[top];
    }
    const uint32_t done = DWT->CYCCNT;
    result->preprocess_us = elapsed_us(ready - start);
    result->invoke_us = elapsed_us(finished - ready);
    result->total_us = elapsed_us(done - start);
    return VE_OK;
}
#endif
#endif
