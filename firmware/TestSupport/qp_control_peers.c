#include "qp_board.h"
#include "qp_diagnostics.h"
#include "qp_control_signals.h"
#include "measurements.h"
#include "platform_perf.h"
#include "platform_uart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    TEST_CONSOLE_PRIORITY = 3U, TEST_STORAGE_PRIORITY = 2U,
    TEST_CONSOLE_QUEUE = 12U, TEST_STORAGE_QUEUE = 6U,
    TEST_CONSOLE_STACK = 768U, TEST_STORAGE_STACK = 384U,
    TEST_FRAME_CHUNK = 512U, TEST_STORAGE_DELAY_MS = 80U
};

typedef struct {
    QActive super;
    qp_request_id_t sequence, waiting;
    qp_frame_view_t view;
    size_t offset;
    uint32_t hash, command_started, received_cycles;
} test_console_t;

typedef struct {
    QActive super;
    QTimeEvt finish;
    qp_request_id_t request;
    qp_frame_view_t view;
    inspection_record_t row;
} test_storage_t;

static test_console_t console;
static test_storage_t storage;
static QEvtPtr console_queue[TEST_CONSOLE_QUEUE], storage_queue[TEST_STORAGE_QUEUE];
static StackType_t console_stack[TEST_CONSOLE_STACK], storage_stack[TEST_STORAGE_STACK];
static const QEvt start = QEVT_INITIALIZER(QP_TEST_START_SIG);
static const QEvt uart = QEVT_INITIALIZER(QP_TEST_UART_SIG);
static const QEvt scan = QEVT_INITIALIZER(QP_TEST_SCAN_SIG);

QActive * const qp_test_console_ao = &console.super;
QActive * const qp_test_storage_ao = &storage.super;

static void console_output(const char *line)
{
    (void)platform_uart_write(line);
}

static bool number(const char *text, unsigned limit, unsigned *out)
{
    if (*text < '0' || *text > '9') { return false; }
    char *end;
    const unsigned long parsed = strtoul(text, &end, 10);
    if (*end != '\0' || parsed > limit) { return false; }
    *out = (unsigned)parsed;
    return true;
}

static void queue_stats(void)
{
    qp_queue_stat_t stats[QF_MAX_ACTIVE];
    const size_t count = qp_diag_queue_snapshot(stats, Q_DIM(stats));
    char line[112];
    for (size_t i = 0U; i < count; ++i) {
        (void)snprintf(line, sizeof(line), "QSTAT %s capacity=%u peak=%u dropped=%lu\r\n",
                       stats[i].name, (unsigned)stats[i].capacity, (unsigned)stats[i].peak,
                       (unsigned long)stats[i].dropped);
        console_output(line);
    }
    qp_pool_stat_t pool;
    if (qp_diag_pool_snapshot(1U, &pool)) {
        (void)snprintf(line, sizeof(line), "QSTAT pool=1 used=%u free=%u min_free=%u\r\n",
                       (unsigned)pool.used, (unsigned)pool.free, (unsigned)pool.min_free);
        console_output(line);
    }
}

static void command(test_console_t *me, const char *line)
{
    if (strcmp(line, "measure stop") == 0) {
        console_output(measurements_stop() ? "measure: OK\r\n" : "measure: INVALID\r\n");
        return;
    }
    if (strncmp(line, "measure start S", 15U) == 0 && strlen(line) == 16U) {
        console_output(measurements_start(line[15]) ? "measure: OK\r\n" : "measure: INVALID\r\n");
        return;
    }
    if (strcmp(line, "tasks") == 0) {
        (void)measurements_report_tasks();
        return;
    }
    if (strcmp(line, "qstat") == 0) {
        queue_stats();
        return;
    }
    if (strncmp(line, "echo ", 5U) == 0) {
        console_output(line + 5U);
        console_output("\r\n");
        return;
    }
    if (me->waiting != 0U) {
        console_output("control-test: BUSY\r\n");
        return;
    }
    qp_command_t op;
    unsigned value = 0U;
    if (strcmp(line, "status") == 0) { op = QP_CMD_STATUS; }
    else if (strcmp(line, "stats") == 0) { op = QP_CMD_STATS; }
    else if (strcmp(line, "snap") == 0) { op = QP_CMD_SNAP; }
    else if (strcmp(line, "tune") == 0) { op = QP_CMD_TUNE_GET; }
    else if (strcmp(line, "tune save") == 0) { op = QP_CMD_TUNE_SAVE; }
    else if (strcmp(line, "marker off") == 0) { op = QP_CMD_MARKER_SET; }
    else if (strncmp(line, "marker ", 7U) == 0 && number(line + 7U, 15U, &value)) {
        op = QP_CMD_MARKER_SET;
        value = 1U << value;
    } else if (strncmp(line, "gate ", 5U) == 0 && number(line + 5U, 180U, &value)) { op = QP_CMD_GATE; }
    else if (strncmp(line, "light ", 6U) == 0 && number(line + 6U, 100U, &value)) { op = QP_CMD_LIGHT; }
    else {
        console_output("QP TEST commands: status, marker, light, gate, snap, tune, stats, tasks, qstat, measure, echo\r\n");
        return;
    }
    qp_command_request_evt_t *request = Q_NEW_X(qp_command_request_evt_t, 2U, QP_COMMAND_REQUEST_SIG);
    if (request == NULL) {
        qp_diag_count_drop(&me->super);
        console_output("control-test: BUSY\r\n");
        return;
    }
    if (++me->sequence == 0U) { ++me->sequence; }
    request->request_id = me->sequence;
    request->command = op;
    if (op == QP_CMD_MARKER_SET) { request->args.allowed_markers = (uint16_t)value; }
    else if (op == QP_CMD_GATE) { request->args.gate_angle = (uint16_t)value; }
    else if (op == QP_CMD_LIGHT) { request->args.light_percent = (uint8_t)value; }
    if (QACTIVE_POST_X(qp_controller_ao, &request->super, 0U, me)) {
        me->waiting = me->sequence;
    } else {
        qp_diag_count_drop(&me->super);
        console_output("control-test: BUSY\r\n");
    }
}

static void finish_timing(test_console_t *me)
{
    if (me->command_started != 0U) {
        measurements_console_done(me->command_started, true, me->received_cycles);
        me->command_started = 0U;
    }
}

static void command_reply(test_console_t *me, const qp_command_reply_evt_t *reply)
{
    if (reply->request_id != me->waiting) { return; }
    char line[200];
    if (reply->result == QP_RESULT_OK && reply->command == QP_CMD_SNAP) {
        me->view = reply->data.snap;
        me->offset = 0U;
        me->hash = 2166136261UL;
        QACTIVE_POST(&me->super, &scan, me);
        return;
    }
    me->waiting = 0U;
    if (reply->result == QP_RESULT_OK && reply->command == QP_CMD_STATUS) {
        const qp_inspection_status_t *status = &reply->data.status;
        (void)snprintf(line, sizeof(line),
                       "QP TEST storage=RAM inspection=%s mode=%s error=%s raw=%u beam=%s camera=%s inference=%s motor=%s\r\n",
                       inspection_state_name(status->state), status->automatic ? "AUTO" : "MANUAL",
                       inspection_error_name(status->error), (unsigned)status->sensor_raw,
                       !status->beam_calibrated ? "UNCALIBRATED" : !status->beam_known ? "UNKNOWN" :
                       status->beam_blocked ? "BLOCKED" : "CLEAR", status->camera_ready ? "READY" : "UNAVAILABLE",
                       status->inference_ready ? "READY" : "UNAVAILABLE", status->motor_running ? "ON" : "OFF");
    } else if (reply->result == QP_RESULT_OK && reply->command == QP_CMD_STATS) {
        (void)snprintf(line, sizeof(line), "QP TEST seq=%lu capture_us=%lu inference_us=%lu cycle_ms=%lu\r\n",
                       (unsigned long)reply->data.metrics.sequence,
                       (unsigned long)reply->data.metrics.capture_us,
                       (unsigned long)reply->data.metrics.inference_us,
                       (unsigned long)reply->data.metrics.cycle_ms);
    } else if (reply->result == QP_RESULT_OK && reply->command == QP_CMD_TUNE_GET) {
        const inspection_config_t *tune = &reply->data.tuning;
        (void)snprintf(line, sizeof(line), "QP TEST tune angles=%u/%u/%u beam=%u/%u gate_ms=%lu jam_ms=%lu\r\n",
                       (unsigned)tune->pass_angle, (unsigned)tune->reject_angle, (unsigned)tune->neutral_angle,
                       (unsigned)tune->block_threshold, (unsigned)tune->clear_threshold,
                       (unsigned long)tune->gate_hold_ms, (unsigned long)tune->jam_timeout_ms);
    } else {
        (void)snprintf(line, sizeof(line), "QP TEST command=%u result=%u storage=%u\r\n",
                       (unsigned)reply->command, (unsigned)reply->result, (unsigned)reply->storage_result);
    }
    console_output(line);
    finish_timing(me);
}

static void scan_frame(test_console_t *me)
{
    const size_t left = me->view.frame.bytes - me->offset;
    const size_t count = left < TEST_FRAME_CHUNK ? left : TEST_FRAME_CHUNK;
    for (size_t i = 0U; i < count; ++i) {
        me->hash = (me->hash ^ me->view.frame.pixels[me->offset + i]) * 16777619UL;
    }
    me->offset += count;
    if (me->offset != me->view.frame.bytes) {
        QACTIVE_POST(&me->super, &scan, me);
        return;
    }
    char line[80];
    (void)snprintf(line, sizeof(line), "QP TEST snap: %u x %u checksum=%08lx\r\n",
                   (unsigned)me->view.frame.width, (unsigned)me->view.frame.height,
                   (unsigned long)me->hash);
    qp_frame_consumed_evt_t *done = Q_NEW(qp_frame_consumed_evt_t, QP_FRAME_CONSUMED_SIG);
    done->request_id = me->waiting;
    done->lease_id = me->view.lease_id;
    done->result = QP_RESULT_OK;
    me->waiting = 0U;
    me->view = (qp_frame_view_t){0};
    QACTIVE_POST(qp_controller_ao, &done->super, me);
    console_output(line);
    finish_timing(me);
}

static QState console_ready(test_console_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_TEST_START_SIG:
        qp_board_test_uart_enable();
        console_output("VerifEye QP CONTROL TEST (RAM storage)\r\n");
        QACTIVE_POST(&me->super, &uart, me);
        return Q_HANDLED();
    case QP_TEST_UART_SIG: {
        char line[PLATFORM_UART_LINE_CAPACITY];
        uint32_t received;
        if (platform_uart_read_line(line, sizeof(line), &received)) {
            const qp_request_id_t previous = me->waiting;
            const uint32_t start_cycles = measurements_mark();
            command(me, line);
            if (me->waiting != previous) {
                me->command_started = start_cycles;
                me->received_cycles = received;
            } else if (start_cycles != 0U) {
                measurements_console_done(start_cycles, true, received);
            }
            if (!QACTIVE_POST_X(&me->super, &uart, 0U, me)) {
                qp_diag_count_drop(&me->super);
            }
        }
        return Q_HANDLED();
    }
    case QP_COMMAND_REPLY_SIG:
        command_reply(me, (const qp_command_reply_evt_t *)event);
        return Q_HANDLED();
    case QP_TEST_SCAN_SIG:
        scan_frame(me);
        return Q_HANDLED();
    case QP_TEST_RECORD_SIG: {
        const qp_test_record_evt_t *record = (const qp_test_record_evt_t *)event;
        char line[120];
        (void)snprintf(line, sizeof(line), "QP TEST record=%lu outcome=%s defect_bytes=%lu error=%s\r\n",
                       (unsigned long)record->sequence,
                       record->outcome == INS_PASS ? "PASS" : record->outcome == INS_REJECT ? "REJECT" : "ERROR",
                       (unsigned long)record->defect_bytes, inspection_error_name(record->error));
        console_output(line);
        return Q_HANDLED();
    }
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState console_initial(test_console_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&console_ready);
}

static void storage_reply(qp_request_id_t id, qp_storage_op_t op,
                          storage_result_t result, qp_lease_id_t lease)
{
    qp_storage_reply_evt_t *reply = Q_NEW(qp_storage_reply_evt_t, QP_STORAGE_REPLY_SIG);
    reply->request_id = id;
    reply->operation = op;
    reply->result = result;
    reply->consumed_lease_id = lease;
    reply->started_ms = 0U;
    reply->started_cycles = 0U;
    reply->elapsed_cycles = 0U;
    reply->elapsed_ms = 0U;
    QACTIVE_POST(qp_controller_ao, &reply->super, NULL);
}

static QState storage_ready(test_storage_t * const me, const QEvt * const event);

static QState storage_waiting(test_storage_t * const me, const QEvt * const event)
{
    switch (event->sig) {
    case QP_TEST_STORE_DONE_SIG: {
        const bool valid = me->view.lease_id == 0U || inspection_frame_valid(&me->view.frame, false);
        qp_test_record_evt_t *report = Q_NEW(qp_test_record_evt_t, QP_TEST_RECORD_SIG);
        report->sequence = me->row.sequence;
        report->outcome = me->row.outcome;
        report->error = me->row.error;
        report->defect_bytes = (uint32_t)me->view.frame.bytes;
        const qp_lease_id_t lease = me->view.lease_id;
        me->view = (qp_frame_view_t){0};
        storage_reply(me->request, QP_STORAGE_SORT, valid ? STORAGE_OK : STORAGE_INVALID, lease);
        QACTIVE_POST(qp_test_console_ao, &report->super, me);
        return Q_TRAN(&storage_ready);
    }
    case QP_CANCEL_SIG:
        if (((const qp_cancel_evt_t *)event)->request_id == me->request) {
            (void)QTimeEvt_disarm(&me->finish);
            const qp_lease_id_t lease = me->view.lease_id;
            me->view = (qp_frame_view_t){0};
            storage_reply(me->request, QP_STORAGE_SORT, STORAGE_BUSY, lease);
            return Q_TRAN(&storage_ready);
        }
        return Q_HANDLED();
    default:
        return Q_SUPER(&QHsm_top);
    }
}

static QState storage_ready(test_storage_t * const me, const QEvt * const event)
{
    if (event->sig != QP_STORAGE_REQUEST_SIG) { return Q_SUPER(&QHsm_top); }
    const qp_storage_request_evt_t *request = (const qp_storage_request_evt_t *)event;
    if (request->operation == QP_STORAGE_SORT) {
        me->request = request->request_id;
        me->view = request->data.sort.defect;
        me->row = request->data.sort.record;
        QTimeEvt_armX(&me->finish, qp_board_ticks(TEST_STORAGE_DELAY_MS), 0U);
        return Q_TRAN(&storage_waiting);
    }
    storage_reply(request->request_id, request->operation,
                  request->operation == QP_STORAGE_LOAD_SETTINGS ? STORAGE_NOT_FOUND : STORAGE_READ_ONLY, 0U);
    return Q_HANDLED();
}

static QState storage_initial(test_storage_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&storage_ready);
}

void qp_test_peers_start(void)
{
    QActive_ctor(&console.super, Q_STATE_CAST(&console_initial));
    qp_board_start_ao(&console.super, "ConsoleTest", TEST_CONSOLE_PRIORITY, console_queue,
                      Q_DIM(console_queue), console_stack, sizeof(console_stack));
    QActive_ctor(&storage.super, Q_STATE_CAST(&storage_initial));
    QTimeEvt_ctorX(&storage.finish, &storage.super, QP_TEST_STORE_DONE_SIG, 0U);
    qp_board_start_ao(&storage.super, "StorageTest", TEST_STORAGE_PRIORITY, storage_queue,
                      Q_DIM(storage_queue), storage_stack, sizeof(storage_stack));
    QACTIVE_POST(&console.super, &start, NULL);
}
