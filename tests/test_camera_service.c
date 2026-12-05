#include "unity.h"
#include "camera_service.h"
#include "camera_work.h"
#include "camera_platform_fake.h"

static bool first_test = true;

static void force_failure(void)
{
    if (g_camera_debug.state == CAMERA_FRAME_READY)
        (void)camera_frame_release(g_camera_debug.sequence);
    if (g_camera_debug.state == CAMERA_IDLE) (void)camera_capture_request();
    if (g_camera_debug.state == CAMERA_CAPTURING)
    {
        camera_platform_fake.report.events = PLATFORM_CAMERA_ERROR;
        camera_service_process();
    }
}

void setUp(void)
{
    if (first_test) { camera_platform_fake_reset(); return; }
    force_failure();
    camera_platform_fake_reset();
    TEST_ASSERT_EQUAL(VE_OK, camera_service_init());
}
void tearDown(void) { first_test = false; }

static void report_completion(void)
{
    camera_platform_fake.now_ms += 42U;
    camera_platform_fake.report.events = PLATFORM_CAMERA_FRAME_END | PLATFORM_CAMERA_DMA_DONE;
    camera_platform_fake.report.remaining_words = 0U;
    camera_platform_fake.report.capture_active = false;
    camera_platform_fake.report.dma_active = false;
    camera_platform_fake.report.frame_end_ms = platform_camera_now_ms();
    camera_platform_fake.report.dma_end_ms = platform_camera_now_ms() - 1U;
}

static void complete(void)
{
    report_completion();
    camera_service_process();
}

static void test_initial_state_and_invalid_get(void)
{
    ve_frame_t frame;
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_capture_request());
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL(VE_INVALID, camera_frame_get(NULL));
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_frame_release(0));
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_service_set_color_bars(true));
    camera_service_process();
}

static void test_success_metadata_and_owned_frame_until_matching_release(void)
{
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    TEST_ASSERT_EQUAL_UINT32(153600, camera_platform_fake.bytes);
    TEST_ASSERT_EQUAL_UINT32(0, (uintptr_t)camera_platform_fake.payload & 31U);
    TEST_ASSERT_EQUAL_UINT32(153664, camera_platform_fake.allocation_bytes);
    camera_platform_fake.payload[0] = 0x00;
    camera_platform_fake.payload[1] = 0xf8; /* RGB565 red, low byte first. */
    uint32_t sequence = g_camera_debug.sequence;
    complete();
    ve_frame_t frame;
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL_PTR(camera_platform_fake.payload, frame.data);
    TEST_ASSERT_EQUAL_HEX8(0xf8, frame.data[1]);
    TEST_ASSERT_EQUAL_UINT32(153600, frame.size_bytes);
    TEST_ASSERT_EQUAL_UINT32(640, frame.stride_bytes);
    TEST_ASSERT_EQUAL_UINT16(320, frame.width);
    TEST_ASSERT_EQUAL_UINT16(240, frame.height);
    TEST_ASSERT_EQUAL_UINT32(frame.width, g_camera_debug.width);
    TEST_ASSERT_EQUAL_UINT32(frame.height, g_camera_debug.height);
    TEST_ASSERT_EQUAL_UINT32(frame.size_bytes, g_camera_debug.payload_bytes);
    TEST_ASSERT_EQUAL_UINT32(frame.stride_bytes, g_camera_debug.stride_bytes);
    TEST_ASSERT_EQUAL(VE_PIX_RGB565, frame.format);
    TEST_ASSERT_EQUAL_UINT32(sequence, frame.sequence);
    TEST_ASSERT_EQUAL_UINT64(5042000, frame.captured_at_us);
    TEST_ASSERT_EQUAL_UINT32(42000, g_camera_debug.capture_elapsed_us);
    TEST_ASSERT_EQUAL_UINT32(38400, g_camera_debug.dma_words);
    TEST_ASSERT_EQUAL_UINT32(0, g_camera_debug.remaining_words);
    TEST_ASSERT_EQUAL_UINT32(1, g_camera_debug.guard_before_ok);
    TEST_ASSERT_EQUAL_UINT32(1, g_camera_debug.guard_after_ok);
    TEST_ASSERT_EQUAL_UINT32(0, g_camera_debug.byte_order);
    TEST_ASSERT_EQUAL(VE_BUSY, camera_capture_request());
    TEST_ASSERT_EQUAL(VE_BUSY, camera_service_set_color_bars(true));
    unsigned inits = camera_platform_fake.inits;
    TEST_ASSERT_EQUAL(VE_OK, camera_service_init());
    TEST_ASSERT_EQUAL_UINT(inits, camera_platform_fake.inits);
    TEST_ASSERT_EQUAL(VE_INVALID, camera_frame_release(sequence + 1));
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_release(sequence));
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_frame_release(sequence));
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    TEST_ASSERT_NOT_EQUAL(sequence, g_camera_debug.sequence);
}

static void test_busy_during_capture_and_no_frame_polling(void)
{
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    TEST_ASSERT_EQUAL(VE_BUSY, camera_capture_request());
    TEST_ASSERT_EQUAL(VE_BUSY, camera_service_set_color_bars(false));
    unsigned inits = camera_platform_fake.inits;
    TEST_ASSERT_EQUAL(VE_OK, camera_service_init());
    TEST_ASSERT_EQUAL_UINT(inits, camera_platform_fake.inits);
    ve_frame_t frame = {.size_bytes = 123};
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL_UINT32(123, frame.size_bytes);
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
}

static void test_frame_end_alone_times_out_and_recovers(void)
{
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    uint32_t old_sequence = g_camera_debug.sequence;
    camera_platform_fake.report.events = PLATFORM_CAMERA_FRAME_END;
    camera_platform_fake.report.remaining_words = 1;
    camera_platform_fake.report.capture_active = false;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    camera_platform_fake.now_ms += CAMERA_CAPTURE_TIMEOUT_MS;
    camera_service_process();
    ve_frame_t frame;
    TEST_ASSERT_EQUAL(VE_TIMEOUT, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL_UINT32(1, g_camera_debug.remaining_words);
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.report.generation = old_sequence;
    complete(); /* Old-generation success must not complete the new frame. */
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    camera_platform_fake.report.events = PLATFORM_CAMERA_ERROR;
    camera_service_process(); /* Even stale errors must not fail the new one. */
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    camera_platform_fake.report.generation = g_camera_debug.sequence;
    complete();
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_get(&frame));
}

static void test_dma_done_alone_and_callback_order(void)
{
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.report.events = PLATFORM_CAMERA_DMA_DONE;
    camera_platform_fake.report.remaining_words = 0;
    camera_platform_fake.report.dma_active = false;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    complete();
    ve_frame_t frame;
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_release(frame.sequence));
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.report.events = PLATFORM_CAMERA_FRAME_END;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    complete();
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_get(&frame));
}

static void test_flags_cannot_override_length_or_active_hardware(void)
{
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.report.events = PLATFORM_CAMERA_FRAME_END | PLATFORM_CAMERA_DMA_DONE;
    camera_service_process(); /* Count and active bits disagree. */
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    camera_platform_fake.report.remaining_words = 0;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    camera_platform_fake.report.capture_active = false;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    complete();
    TEST_ASSERT_EQUAL(CAMERA_FRAME_READY, g_camera_debug.state);
}

static void test_timeout_at_tick_wrap_and_success_after_error(void)
{
    camera_platform_fake.now_ms = UINT32_MAX - 10ULL;
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.now_ms += CAMERA_CAPTURE_TIMEOUT_MS - 1;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_CAPTURING, g_camera_debug.state);
    camera_platform_fake.now_ms++;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_FAILED, g_camera_debug.state);
    TEST_ASSERT_EQUAL(VE_TIMEOUT, g_camera_debug.result);
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    complete();
    TEST_ASSERT_EQUAL(CAMERA_FRAME_READY, g_camera_debug.state);
}

static void test_deadline_uses_hardware_event_time_not_foreground_observation(void)
{
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    /* Hardware finishes on time; foreground is delayed until after timeout. */
    camera_platform_fake.report.events = PLATFORM_CAMERA_FRAME_END | PLATFORM_CAMERA_DMA_DONE;
    camera_platform_fake.report.remaining_words = 0;
    camera_platform_fake.report.capture_active = camera_platform_fake.report.dma_active = false;
    camera_platform_fake.report.frame_end_ms = 5050;
    camera_platform_fake.report.dma_end_ms = 5051;
    camera_platform_fake.now_ms += 1500;
    camera_service_process();
    TEST_ASSERT_EQUAL(CAMERA_FRAME_READY, g_camera_debug.state);
    TEST_ASSERT_EQUAL_UINT32(51000, g_camera_debug.capture_elapsed_us);
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_release(g_camera_debug.sequence));
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.now_ms += CAMERA_CAPTURE_TIMEOUT_MS;
    complete();
    TEST_ASSERT_EQUAL(VE_TIMEOUT, g_camera_debug.result);
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.report.events = PLATFORM_CAMERA_FRAME_END | PLATFORM_CAMERA_DMA_DONE;
    camera_platform_fake.report.remaining_words = 0;
    camera_platform_fake.report.capture_active = camera_platform_fake.report.dma_active = false;
    camera_platform_fake.report.frame_end_ms = platform_camera_now_ms() + 1;
    camera_platform_fake.report.dma_end_ms = platform_camera_now_ms() + CAMERA_CAPTURE_TIMEOUT_MS;
    camera_platform_fake.now_ms += CAMERA_CAPTURE_TIMEOUT_MS;
    camera_service_process();
    TEST_ASSERT_EQUAL(VE_TIMEOUT, g_camera_debug.result);
}

static void test_errors_dominate_completion_and_recovery(void)
{
    for (unsigned kind = 0; kind < 3; ++kind)
    {
        TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
        if (kind == 0) camera_platform_fake.report.events = PLATFORM_CAMERA_ERROR;
        if (kind == 1) camera_platform_fake.report.dcmi_error = 2;
        if (kind == 2) camera_platform_fake.report.dma_error = 4;
        camera_service_process();
        ve_frame_t frame;
        TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_frame_get(&frame));
        TEST_ASSERT_EQUAL(CAMERA_FAILED, g_camera_debug.state);
    }
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    camera_platform_fake.fail_on_stop = true;
    complete(); /* A fault discovered during final quiescence defeats success. */
    TEST_ASSERT_EQUAL(VE_IO_ERROR, g_camera_debug.result);
    camera_platform_fake.fail_on_stop = false;
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    complete();
    TEST_ASSERT_EQUAL(CAMERA_FRAME_READY, g_camera_debug.state);
}

static void test_start_and_stop_failures_are_not_frames(void)
{
    camera_platform_fake.start_result = VE_IO_ERROR;
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_capture_request());
    TEST_ASSERT_EQUAL(CAMERA_FAILED, g_camera_debug.state);
    camera_platform_fake.start_result = VE_OK;
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    unsigned invalidations = camera_platform_fake.completed;
    camera_platform_fake.stop_result = VE_IO_ERROR;
    complete();
    TEST_ASSERT_EQUAL_UINT(invalidations, camera_platform_fake.completed);
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_capture_request());
    camera_platform_fake.stop_result = VE_OK;
    TEST_ASSERT_EQUAL(VE_OK, camera_service_init());
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
}

static void test_both_guard_regions_are_checked_before_publishing(void)
{
    for (unsigned side = 0; side < 2; ++side)
    {
        TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
        uint32_t index = side == 0 ? 0 : camera_platform_fake.allocation_bytes - 1;
        camera_platform_fake.allocation[index] ^= 1;
        complete();
        TEST_ASSERT_EQUAL(CAMERA_FAILED, g_camera_debug.state);
        TEST_ASSERT_EQUAL_UINT32(side == 0 ? 0 : 1, g_camera_debug.guard_before_ok);
        TEST_ASSERT_EQUAL_UINT32(side == 0 ? 1 : 0, g_camera_debug.guard_after_ok);
        TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_capture_request());
        TEST_ASSERT_EQUAL(VE_OK, camera_service_init());
    }
}

static void test_init_failures_report_register_and_can_retry(void)
{
    force_failure();
    camera_platform_fake.init_result = VE_INVALID;
    TEST_ASSERT_EQUAL(VE_INVALID, camera_service_init());
    camera_platform_fake.init_result = VE_OK;
    camera_platform_fake.invalid_ops = true;
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_service_init());
    camera_platform_fake.invalid_ops = false;
    camera_sensor_fake_reset();
    camera_sensor_fake.fail_read = 1;
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_service_init());
    TEST_ASSERT_EQUAL_HEX16(0x300a, g_camera_debug.failed_register);
    TEST_ASSERT_EQUAL(OV5640_ERROR_READ, g_camera_debug.sensor_error);
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_capture_request());
    camera_sensor_fake_reset();
    TEST_ASSERT_EQUAL(VE_OK, camera_service_init());
}

static void test_scene_and_bars_options_and_configuration_error(void)
{
    TEST_ASSERT_EQUAL(VE_OK, camera_service_set_color_bars(true));
    TEST_ASSERT_EQUAL_UINT32(1, g_camera_debug.color_bars);
    TEST_ASSERT_EQUAL(VE_OK, camera_service_set_color_bars(false));
    TEST_ASSERT_EQUAL_UINT32(0, g_camera_debug.color_bars);
    camera_sensor_fake.fail_write = camera_sensor_fake.writes + 1;
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_service_set_color_bars(true));
    TEST_ASSERT_EQUAL_HEX16(0x5584, g_camera_debug.failed_register);
    ve_frame_t view;
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_frame_get(&view));
    TEST_ASSERT_EQUAL(CAMERA_FAILED, g_camera_debug.state);
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_capture_request());
}

static void command(uint32_t cmd)
{
    g_camera_debug.command = cmd;
    camera_service_process();
    camera_diagnostic_process();
    TEST_ASSERT_EQUAL_UINT32(0, g_camera_debug.command);
}

static void test_capture_poll_does_not_dispatch_blocking_diagnostics(void)
{
    unsigned writes = camera_sensor_fake.writes;
    g_camera_debug.command = CAMERA_DEBUG_COLOR_BARS;
    camera_service_process();
    TEST_ASSERT_EQUAL_UINT(writes, camera_sensor_fake.writes);
    TEST_ASSERT_EQUAL_UINT32(CAMERA_DEBUG_COLOR_BARS, g_camera_debug.command);
    camera_diagnostic_process();
    TEST_ASSERT_EQUAL_UINT32(0, g_camera_debug.command);
    TEST_ASSERT_EQUAL(VE_OK, g_camera_debug.command_result);
}

static void test_debug_mailbox_deliberate_capture_release_and_modes(void)
{
    command(CAMERA_DEBUG_COLOR_BARS);
    TEST_ASSERT_EQUAL(VE_OK, g_camera_debug.command_result);
    TEST_ASSERT_EQUAL_UINT32(1, g_camera_debug.color_bars);
    command(CAMERA_DEBUG_SCENE);
    TEST_ASSERT_EQUAL_UINT32(0, g_camera_debug.color_bars);
    const unsigned writes = camera_sensor_fake.writes;
    command(CAMERA_DEBUG_REINITIALIZE);
    TEST_ASSERT_EQUAL(VE_OK, g_camera_debug.command_result);
    TEST_ASSERT_GREATER_THAN_UINT(writes, camera_sensor_fake.writes);
    command(123);
    TEST_ASSERT_EQUAL(VE_INVALID, g_camera_debug.command_result);
    command(CAMERA_DEBUG_CAPTURE);
    command(CAMERA_DEBUG_REINITIALIZE);
    TEST_ASSERT_EQUAL(VE_BUSY, g_camera_debug.command_result);
    command(CAMERA_DEBUG_CAPTURE);
    TEST_ASSERT_EQUAL(VE_BUSY, g_camera_debug.command_result);
    complete();
    g_camera_debug.release_sequence = g_camera_debug.sequence;
    command(CAMERA_DEBUG_RELEASE);
    TEST_ASSERT_EQUAL(VE_OK, g_camera_debug.command_result);
    TEST_ASSERT_EQUAL(CAMERA_IDLE, g_camera_debug.state);
}

static void test_incremental_configuration_rejects_a_mismatch_then_retries(void)
{
    const ov5640_config_step_t verify = {OV5640_CONFIG_VERIFY, 0x503dU, 0U};
    TEST_ASSERT_EQUAL(VE_OK, camera_service_config_begin());
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_capture_request());
    TEST_ASSERT_FALSE(camera_service_config_result(&verify, true, 0x80U));
    TEST_ASSERT_EQUAL(CAMERA_FAILED, g_camera_debug.state);
    TEST_ASSERT_EQUAL(OV5640_ERROR_VERIFY, g_camera_debug.sensor_error);
    TEST_ASSERT_EQUAL_HEX16(verify.reg, g_camera_debug.failed_register);

    TEST_ASSERT_EQUAL(VE_OK, camera_service_config_begin());
    ov5640_config_step_t step;
    for (size_t i = 0U; ov5640_config_step(i, false, &step); ++i)
    {
        uint8_t observed = step.value;
        if (step.kind == OV5640_CONFIG_ID_HIGH) { observed = 0x56U; }
        if (step.kind == OV5640_CONFIG_ID_LOW) { observed = 0x40U; }
        TEST_ASSERT_TRUE(camera_service_config_result(&step, true, observed));
    }
    camera_service_config_finish();
    TEST_ASSERT_EQUAL(CAMERA_IDLE, g_camera_debug.state);
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    TEST_ASSERT_EQUAL(VE_BUSY, camera_service_config_begin());
}

static void test_cancel_stops_an_active_capture_and_preserves_an_owned_frame(void)
{
    ve_frame_t frame;
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    const unsigned stops = camera_platform_fake.stops;
    camera_capture_cancel();
    TEST_ASSERT_EQUAL_UINT(stops + 1U, camera_platform_fake.stops);
    TEST_ASSERT_EQUAL(VE_TIMEOUT, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL(VE_OK, camera_capture_request());
    complete();
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_get(&frame));
    const uint32_t sequence = frame.sequence;
    const unsigned stops_after_completion = camera_platform_fake.stops;
    camera_capture_cancel();
    TEST_ASSERT_EQUAL_UINT(stops_after_completion, camera_platform_fake.stops);
    TEST_ASSERT_EQUAL(VE_BUSY, camera_service_config_begin());
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_get(&frame));
    TEST_ASSERT_EQUAL_UINT32(sequence, frame.sequence);
    TEST_ASSERT_EQUAL(VE_OK, camera_frame_release(sequence));
}

static unsigned wakeups;
static void wake_worker(void) { ++wakeups; }

ve_result_t platform_inference_run(const ve_frame_t *frame, inference_result_t *result)
{
    TEST_ASSERT_EQUAL_PTR(camera_platform_fake.payload, frame->data);
    *result = (inference_result_t){.frame_sequence = frame->sequence, .class_id = 3U};
    return VE_OK;
}

static void test_worker_defers_capture_and_keeps_frame_until_matching_release(void)
{
    camera_work_init(wake_worker);
    wakeups = 0U;
    ve_frame_t frame;
    TEST_ASSERT_EQUAL(VE_OK, camera_work_capture());
    TEST_ASSERT_EQUAL_UINT(1U, wakeups);
    TEST_ASSERT_EQUAL(CAMERA_IDLE, g_camera_debug.state);
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_work_get_frame(&frame));
    TEST_ASSERT_TRUE(camera_work_step());
    report_completion();
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_get_frame(&frame));
    TEST_ASSERT_EQUAL_PTR(camera_platform_fake.payload, frame.data);

    inference_result_t prediction;
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_infer(frame.sequence, &prediction));
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_infer(frame.sequence, &prediction));
    TEST_ASSERT_EQUAL_UINT(2U, wakeups);
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_release(frame.sequence));
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_INVALID, camera_work_infer(frame.sequence + 1U, &prediction));
    TEST_ASSERT_EQUAL(VE_OK, camera_work_infer(frame.sequence, &prediction));
    TEST_ASSERT_EQUAL_UINT32(frame.sequence, prediction.frame_sequence);
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_capture());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_release(frame.sequence));
    TEST_ASSERT_EQUAL(VE_OK, camera_work_capture());
}

static void test_worker_can_discard_inference_result_and_accept_another_capture(void)
{
    camera_work_init(wake_worker);
    ve_frame_t frame;
    inference_result_t prediction;
    TEST_ASSERT_EQUAL(VE_OK, camera_work_capture());
    TEST_ASSERT_TRUE(camera_work_step());
    report_completion();
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_get_frame(&frame));
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_infer(frame.sequence, &prediction));
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_release(frame.sequence));
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_release(frame.sequence));
    TEST_ASSERT_EQUAL(VE_OK, camera_work_capture());
}

static void test_worker_recovers_after_a_failed_capture(void)
{
    camera_work_init(wake_worker);
    wakeups = 0U;
    ve_frame_t frame;
    camera_platform_fake.start_result = VE_NOT_READY;
    TEST_ASSERT_EQUAL(VE_OK, camera_work_capture());
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_capture());
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_work_get_frame(&frame));
    TEST_ASSERT_EQUAL(VE_INVALID, camera_work_get_frame(&frame));

    camera_platform_fake.start_result = VE_OK;
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_recover());
    TEST_ASSERT_TRUE(camera_work_active());
    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_recover());
    TEST_ASSERT_EQUAL_UINT(2U, wakeups);
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_FALSE(camera_work_active());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_recover());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_capture());
    TEST_ASSERT_TRUE(camera_work_step());
    TEST_ASSERT_TRUE(camera_work_step());
    report_completion();
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_get_frame(&frame));
}

static void test_worker_cannot_reinitialize_while_the_frame_is_owned(void)
{
    camera_work_init(wake_worker);
    ve_frame_t frame;
    inference_result_t prediction;
    TEST_ASSERT_EQUAL(VE_NOT_READY, camera_work_infer(0U, &prediction));
    TEST_ASSERT_EQUAL(VE_OK, camera_work_capture());
    TEST_ASSERT_TRUE(camera_work_step());
    report_completion();
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_OK, camera_work_get_frame(&frame));
    TEST_ASSERT_EQUAL(VE_INVALID, camera_work_infer(frame.sequence + 1U, &prediction));

    TEST_ASSERT_EQUAL(VE_BUSY, camera_work_recover());
    TEST_ASSERT_FALSE(camera_work_step());
    TEST_ASSERT_EQUAL(VE_IO_ERROR, camera_work_recover());
    TEST_ASSERT_EQUAL(CAMERA_FRAME_READY, g_camera_debug.state);
    TEST_ASSERT_EQUAL(VE_OK, camera_work_release(frame.sequence));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_initial_state_and_invalid_get);
    RUN_TEST(test_success_metadata_and_owned_frame_until_matching_release);
    RUN_TEST(test_busy_during_capture_and_no_frame_polling);
    RUN_TEST(test_frame_end_alone_times_out_and_recovers);
    RUN_TEST(test_dma_done_alone_and_callback_order);
    RUN_TEST(test_flags_cannot_override_length_or_active_hardware);
    RUN_TEST(test_timeout_at_tick_wrap_and_success_after_error);
    RUN_TEST(test_deadline_uses_hardware_event_time_not_foreground_observation);
    RUN_TEST(test_errors_dominate_completion_and_recovery);
    RUN_TEST(test_start_and_stop_failures_are_not_frames);
    RUN_TEST(test_both_guard_regions_are_checked_before_publishing);
    RUN_TEST(test_init_failures_report_register_and_can_retry);
    RUN_TEST(test_scene_and_bars_options_and_configuration_error);
    RUN_TEST(test_capture_poll_does_not_dispatch_blocking_diagnostics);
    RUN_TEST(test_debug_mailbox_deliberate_capture_release_and_modes);
    RUN_TEST(test_incremental_configuration_rejects_a_mismatch_then_retries);
    RUN_TEST(test_cancel_stops_an_active_capture_and_preserves_an_owned_frame);
    RUN_TEST(test_worker_defers_capture_and_keeps_frame_until_matching_release);
    RUN_TEST(test_worker_can_discard_inference_result_and_accept_another_capture);
    RUN_TEST(test_worker_recovers_after_a_failed_capture);
    RUN_TEST(test_worker_cannot_reinitialize_while_the_frame_is_owned);
    return UNITY_END();
}
