#if INFERENCE_DIAGNOSTIC
#include "platform_inference.h"
#include "../../AI/backend.h"
#include "stm32f7xx.h"
#include <string.h>

void platform_inference_publish(void *aligned_report, uint32_t bytes)
{
    /* Make the completed report visible to ST-LINK outside the timed interval. */
    if ((SCB->CCR & SCB_CCR_DC_Msk) != 0U)
        SCB_CleanDCache_by_Addr(aligned_report, (int32_t)bytes);
}

void platform_inference_init(inference_setup_t *setup)
{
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
}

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
    unsigned top = 0, max_diff = 0;
    for (unsigned i = 0; i < INFERENCE_CLASSES; ++i) {
        if (result->scores[i] > result->scores[top]) top = i;
        int delta = result->scores[i] - ref->expected[i];
        unsigned diff = (unsigned)(delta < 0 ? -delta : delta);
        if (diff > max_diff) max_diff = diff;
    }
    result->predicted_id = (uint8_t)top;
    result->predicted_name = ai_labels[top];
    result->max_abs_difference = (uint8_t)max_diff;
}
#endif
