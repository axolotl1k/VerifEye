#include "qp_io_private.h"

#include "platform_flash.h"
#include "platform_perf.h"
#include "qsafe.h"
#include "storage.h"

enum { STORAGE_PRIORITY = 2U, STORAGE_QUEUE_LENGTH = 8U };
enum { FLASH_STACK_WORDS = 1280U, FLASH_GUARD_WORDS = 8U, DISPATCH_STACK_WORDS = 768U };
enum { FLASH_BOTTOM_GUARD = 8U };

typedef enum { FLASH_MOUNT, FLASH_CONTROLLER, FLASH_FILESYSTEM, FLASH_WRITE, FLASH_CANCEL } flash_work_t;

typedef struct {
    QActive super;
    QActive *controller;
    QTimeEvt flash_resume;
    QEQueue deferred;
    StackType_t *dispatch_sp, *flash_sp;
    flash_work_t work;
    QState work_result;
    bool continuing, finished;
    void (*select_flash)(bool);
    uint32_t slice_started;
    union {
        qp_storage_request_evt_t controller;
        qp_io_fs_request_t filesystem;
    } input;
    w25q64_t flash;
    storage_result_t health;
    bool flash_ready;
    storage_defect_write_t defect;
    storage_sort_record_t record;
    qp_request_id_t id;
    qp_request_id_t canceled;
    qp_lease_id_t lease;
    uint32_t started_ms, started_cycles, max_step_cycles;
} storage_ao_t;

static storage_ao_t storage;
static QEvtPtr queue[STORAGE_QUEUE_LENGTH];
static QEvtPtr deferred_queue[2];
_Alignas(8) static StackType_t stack[FLASH_STACK_WORDS + FLASH_GUARD_WORDS + DISPATCH_STACK_WORDS];
static const QEvt write_step = QEVT_INITIALIZER(QP_IO_WRITE_STEP_SIG);
QActive * const qp_storage_ao = &storage.super;

static QState storage_ready(storage_ao_t * const me, const QEvt * const event);
static QState storage_writing(storage_ao_t * const me, const QEvt * const event);

static void record_step(storage_ao_t *me, uint32_t started)
{
    const uint32_t elapsed = platform_perf_cycles() - started;
    if (elapsed > me->max_step_cycles) { me->max_step_cycles = elapsed; }
}

static storage_result_t close_result(storage_result_t operation, storage_result_t close)
{
    return operation == STORAGE_OK ? close : operation;
}

static storage_result_t read_file(const qp_io_fs_request_t *request, qp_io_fs_reply_t *reply)
{
    storage_result_t status = platform_storage_open(request->path, STORAGE_READ);
    if (status != STORAGE_OK) { return status; }
    if (request->offset != 0U) { status = platform_storage_seek_read(request->offset); }
    if (status == STORAGE_OK) {
        size_t length = 0U;
        status = platform_storage_read(reply->body.data, sizeof(reply->body.data), &length);
        reply->size = (unsigned)length;
        reply->next_offset = request->offset + (uint32_t)length;
        reply->eof = length < sizeof(reply->body.data);
    }
    return close_result(status, platform_storage_close());
}

static storage_result_t list_directory(const qp_io_fs_request_t *request, qp_io_fs_reply_t *reply)
{
    storage_result_t status = platform_storage_dir_open(request->path);
    if (status != STORAGE_OK) { return status; }
    /* LittleFS includes "." and ".." in its cursor. */
    const uint32_t offset = request->offset == 0U ? 2U : request->offset;
    status = platform_storage_dir_seek(offset);
    if (status == STORAGE_OK) { status = platform_storage_dir_next(&reply->body.entry, &reply->eof); }
    reply->next_offset = offset + 1U;
    return close_result(status, platform_storage_dir_close());
}

static void inspect_health(storage_ao_t *me, storage_result_t status)
{
    if (status == STORAGE_IO || status == STORAGE_CORRUPT ||
        status == STORAGE_READ_ONLY || status == STORAGE_NO_SPACE ||
        status == STORAGE_NOT_MOUNTED) {
        me->health = status;
    }
}

static void refresh_capacity(storage_ao_t *me)
{
    if (me->health != STORAGE_NO_SPACE) { return; }
    const storage_result_t space = storage_inspection_space();
    if (space != STORAGE_OK) { inspect_health(me, space); return; }
    me->health = STORAGE_OK;
    qp_storage_health_evt_t *event = Q_NEW(qp_storage_health_evt_t, QP_STORAGE_HEALTH_SIG);
    event->result = STORAGE_OK;
    QACTIVE_POST(me->controller, &event->super, me);
}

static storage_result_t reset_filesystem(storage_ao_t *me)
{
    if (!me->flash_ready) { return STORAGE_IO; }
    return storage_reformat();
}

static void serve_console(storage_ao_t *me, const qp_io_fs_request_t *request, bool writing)
{
    qp_io_fs_reply_t *reply = Q_NEW(qp_io_fs_reply_t, QP_IO_FS_REPLY_SIG);
    reply->id = request->id;
    reply->op = request->op;
    reply->status = STORAGE_OK;
    reply->eof = false;
    reply->size = 0U;
    reply->next_offset = request->offset;

    if (writing && request->op != IO_FS_STATUS) {
        reply->status = STORAGE_BUSY;
    } else {
        switch (request->op) {
        case IO_FS_STATUS: break;
        case IO_FS_CD:
            reply->status = platform_storage_dir_open(request->path);
            if (reply->status == STORAGE_OK) { reply->status = platform_storage_dir_close(); }
            break;
        case IO_FS_READ: reply->status = read_file(request, reply); break;
        case IO_FS_LIST: reply->status = list_directory(request, reply); break;
        case IO_FS_MKDIR: reply->status = platform_storage_mkdir(request->path); break;
        case IO_FS_WRITE: reply->status = storage_write_text(request->path, request->argument); break;
        case IO_FS_APPEND: reply->status = storage_append_text(request->path, request->argument); break;
        case IO_FS_RENAME:
            reply->status = platform_storage_publish_file(request->path, request->argument);
            break;
        case IO_FS_REMOVE:
            reply->status = platform_storage_remove_file(request->path);
            break;
        case IO_FS_RMDIR: reply->status = platform_storage_remove_empty_dir(request->path); break;
        case IO_FS_FORMAT:
            reply->status = reset_filesystem(me);
            if (reply->status != STORAGE_OK || me->health != STORAGE_NO_SPACE) {
                me->health = reply->status;
            }
            break;
        case IO_FS_TEST: reply->status = storage_write_check(); break;
        default: reply->status = STORAGE_INVALID; break;
        }
    }
    if (reply->status == STORAGE_OK &&
        (request->op == IO_FS_REMOVE || request->op == IO_FS_RMDIR ||
         request->op == IO_FS_FORMAT)) { refresh_capacity(me); }
    inspect_health(me, reply->status);
    reply->health = me->health;
    reply->mounted = platform_storage_mounted();
    reply->read_only = platform_storage_read_only();
    reply->max_storage_cycles = me->max_step_cycles;
    QACTIVE_POST(qp_console_ao, &reply->super, me);
}

static void send_result(storage_ao_t *me, qp_request_id_t id, qp_storage_op_t operation,
                        storage_result_t status, qp_lease_id_t lease, const inspection_config_t *settings,
                        uint32_t started_ms, uint32_t started_cycles)
{
    qp_storage_reply_evt_t *reply = Q_NEW(qp_storage_reply_evt_t, QP_STORAGE_REPLY_SIG);
    reply->request_id = id;
    reply->operation = operation;
    reply->result = status;
    reply->consumed_lease_id = lease;
    if (settings != NULL) { reply->settings = *settings; }
    reply->started_ms = started_ms;
    reply->started_cycles = started_cycles;
    reply->elapsed_ms = platform_perf_ms() - started_ms;
    reply->elapsed_cycles = platform_perf_cycles() - started_cycles;
    QACTIVE_POST(me->controller, &reply->super, me);
}

static storage_sort_record_t to_sort_record(const inspection_record_t *record)
{
    const inspection_prediction_t *prediction = &record->prediction;
    const bool score = prediction->valid || record->outcome == INS_REJECT;
    return (storage_sort_record_t){
        .sequence = record->sequence, .trigger_ms = record->trigger_ms,
        .completed_ms = record->completed_ms,
        .marker_class_id = prediction->valid && prediction->marker_class < 16U ?
                           prediction->marker_class : STORAGE_MARKER_UNKNOWN,
        .outcome = record->outcome == INS_PASS ? STORAGE_SORT_PASS :
                   record->outcome == INS_REJECT ? STORAGE_SORT_REJECT : STORAGE_SORT_ERROR,
        .peak_score = score ? prediction->peak_score : 0,
        .score_scale = score ? prediction->score_scale : 0U,
        .error_name = record->error == INS_ERR_NONE ? NULL : inspection_error_name(record->error),
    };
}

static QState serve_controller(storage_ao_t * const me, const qp_storage_request_evt_t *request)
{
    const uint32_t ms = platform_perf_ms(), cycles = platform_perf_cycles();
    storage_result_t status = STORAGE_INVALID;
    inspection_config_t settings = {0};
    qp_lease_id_t lease = 0U;
    switch (request->operation) {
    case QP_STORAGE_LOAD_SETTINGS:
        status = me->health == STORAGE_OK ? storage_load_settings(&settings) : me->health;
        break;
    case QP_STORAGE_SAVE_SETTINGS:
        status = storage_save_settings(&request->data.settings);
        break;
    case QP_STORAGE_REMOUNT:
        status = !me->flash_ready ? STORAGE_IO :
                 platform_storage_mounted() ? storage_remount() : storage_init(&me->flash);
        me->health = status;
        break;
    case QP_STORAGE_SORT: {
        const qp_frame_view_t *view = &request->data.sort.defect;
        const inspection_frame_t *frame = &view->frame;
        lease = view->lease_id;
        me->record = to_sort_record(&request->data.sort.record);
        if (lease == 0U) {
            status = storage_append_sort(&me->record);
            break;
        }
        const storage_rgb565_frame_t pixels = {
            .pixels = frame->pixels, .bytes = frame->bytes, .sequence = frame->sequence,
            .captured_ms = frame->captured_ms, .width = frame->width,
            .height = frame->height, .stride = frame->stride
        };
        status = storage_defect_begin(&me->defect, &pixels);
        if (status == STORAGE_OK) {
            me->id = request->request_id;
            me->lease = lease;
            me->started_ms = ms;
            me->started_cycles = cycles;
            return Q_TRAN(&storage_writing);
        }
        break;
    }
    }
    inspect_health(me, status);
    send_result(me, request->request_id, request->operation, status, lease, &settings, ms, cycles);
    return Q_HANDLED();
}

static QState finish_sort(storage_ao_t * const me, storage_result_t status)
{
    inspect_health(me, status);
    send_result(me, me->id, QP_STORAGE_SORT, status, me->lease, NULL,
                me->started_ms, me->started_cycles);
    me->id = me->canceled = me->lease = 0U;
    return Q_TRAN(&storage_ready);
}

static void check_stacks(void)
{
    for (size_t i = 0U; i < FLASH_GUARD_WORDS; ++i) {
        if (stack[FLASH_STACK_WORDS + i] != UINT32_C(0x51a7d35c) ||
            stack[FLASH_BOTTOM_GUARD + i] != UINT32_C(0x51a7d35c)) {
            Q_onError("storage_stack", 1);
        }
    }
}

static void wait_for_flash(uint32_t ms)
{
    const uint32_t ticks = ((uint64_t)ms * configTICK_RATE_HZ + 999U) / 1000U;
    QTimeEvt_armX(&storage.flash_resume, ticks != 0U ? ticks : 1U, 0U);
    /* The callback resumes on the existing C stack. LittleFS still observes synchronous I/O. */
    qp_io_flash_switch(&storage.flash_sp, storage.dispatch_sp);
}

static void select_with_budget(bool selected)
{
    storage.select_flash(selected);
    /* Yield only between complete SPI commands with CS inactive. */
    const uint32_t budget = platform_perf_clock_hz() / 2000U;
    if (!selected && budget != 0U && platform_perf_cycles() - storage.slice_started >= budget) {
        wait_for_flash(1U);
    }
}

static QState run_work(storage_ao_t * const me)
{
    switch (me->work) {
    case FLASH_MOUNT: {
        w25q64_ops_t ops = platform_flash_resumable_ops(wait_for_flash);
        me->select_flash = ops.select;
        ops.select = select_with_budget;
        me->flash_ready = w25q64_init(&me->flash, &ops);
        me->health = me->flash_ready ? storage_init(&me->flash) : STORAGE_IO;
        return Q_HANDLED();
    }
    case FLASH_CONTROLLER: return serve_controller(me, &me->input.controller);
    case FLASH_FILESYSTEM:
        serve_console(me, &me->input.filesystem, false);
        return Q_HANDLED();
    case FLASH_WRITE:
        if (me->canceled != me->id) {
            const storage_result_t status = storage_defect_step(&me->defect);
            if (status == STORAGE_BUSY) {
                QACTIVE_POST(&me->super, &write_step, me);
                return Q_HANDLED();
            }
            return finish_sort(me, status == STORAGE_OK ? storage_append_sort(&me->record) : status);
        }
        /* A cancellation can arrive between flash-ready events. */
        /* fall through */
    case FLASH_CANCEL:
        storage_defect_cancel(&me->defect);
        return finish_sort(me, STORAGE_BUSY);
    }
    return Q_HANDLED();
}

static void flash_entry(void)
{
    storage.work_result = run_work(&storage);
    storage.finished = true;
    qp_io_flash_switch(&storage.flash_sp, storage.dispatch_sp);
    Q_onError("storage_context", 1);
}

static QState resume_work(storage_ao_t * const me)
{
    check_stacks();
    const uint32_t started = platform_perf_cycles();
    me->slice_started = started;
    qp_io_flash_switch(&me->dispatch_sp, me->flash_sp);
    record_step(me, started);
    check_stacks();
    if (!me->finished) { return Q_HANDLED(); }
    me->continuing = false;
    if (!me->defect.open) {
        me->canceled = 0U;
        (void)QActive_recall(&me->super, &me->deferred);
    }
    return me->work_result;
}

static QState start_work(storage_ao_t * const me, flash_work_t work)
{
    me->work = work;
    me->continuing = true;
    me->finished = false;
    me->flash_sp = qp_io_flash_context(stack + FLASH_STACK_WORDS, flash_entry);
    return resume_work(me);
}

static void enqueue_controller(storage_ao_t *me, const qp_storage_request_evt_t *request)
{
    if (QActive_defer(&me->super, &me->deferred, &request->super)) { return; }
    const qp_lease_id_t lease = request->operation == QP_STORAGE_SORT ?
                               request->data.sort.defect.lease_id : 0U;
    send_result(me, request->request_id, request->operation, STORAGE_BUSY, lease, NULL,
                platform_perf_ms(), platform_perf_cycles());
}

static QState dispatch(storage_ao_t * const me, const QEvt * const event, bool writing)
{
    switch (event->sig) {
    case QP_IO_FLASH_RESUME_SIG:
        return me->continuing ? resume_work(me) : Q_HANDLED();
    case QP_IO_START_SIG:
        return start_work(me, FLASH_MOUNT);
    case QP_STORAGE_REQUEST_SIG: {
        const qp_storage_request_evt_t *request = (const qp_storage_request_evt_t *)event;
        if (me->continuing || writing) { enqueue_controller(me, request); return Q_HANDLED(); }
        me->input.controller = *request;
        return start_work(me, FLASH_CONTROLLER);
    }
    case QP_IO_FS_REQUEST_SIG: {
        const qp_io_fs_request_t *request = (const qp_io_fs_request_t *)event;
        if (me->continuing || writing) {
            serve_console(me, request, true);
            return Q_HANDLED();
        }
        me->input.filesystem = *request;
        return start_work(me, FLASH_FILESYSTEM);
    }
    case QP_IO_WRITE_STEP_SIG:
        return writing && !me->continuing ? start_work(me, FLASH_WRITE) : Q_HANDLED();
    case QP_CANCEL_SIG: {
        const qp_request_id_t id = ((const qp_cancel_evt_t *)event)->request_id;
        if (writing && me->id == id) {
            if (!me->continuing) { return start_work(me, FLASH_CANCEL); }
            me->canceled = id;
        } else if (me->continuing && me->work == FLASH_CONTROLLER &&
                   me->input.controller.operation == QP_STORAGE_SORT &&
                   me->input.controller.request_id == id) {
            me->canceled = id;
        }
        return Q_HANDLED();
    }
    default: return Q_SUPER(&QHsm_top);
    }
}

static QState storage_ready(storage_ao_t * const me, const QEvt * const event)
{
    return dispatch(me, event, false);
}

static QState storage_writing(storage_ao_t * const me, const QEvt * const event)
{
    if (event->sig == Q_ENTRY_SIG) {
        QACTIVE_POST(&me->super, &write_step, me);
        return Q_HANDLED();
    }
    return dispatch(me, event, true);
}

static QState storage_initial(storage_ao_t * const me, const QEvt * const event)
{
    (void)event;
    return Q_TRAN(&storage_ready);
}

void qp_io_storage_start(QActive *controller)
{
    static const QEvt start = QEVT_INITIALIZER(QP_IO_START_SIG);
    storage.controller = controller;
    storage.health = STORAGE_NOT_MOUNTED;
    QActive_ctor(&storage.super, Q_STATE_CAST(&storage_initial));
    QTimeEvt_ctorX(&storage.flash_resume, &storage.super, QP_IO_FLASH_RESUME_SIG, 0U);
    QEQueue_init(&storage.deferred, deferred_queue, Q_DIM(deferred_queue));
    qp_io_start_ao(&storage.super, "LittleFS", STORAGE_PRIORITY, queue, Q_DIM(queue), stack, sizeof(stack));
    for (size_t i = 0U; i < FLASH_GUARD_WORDS; ++i) {
        stack[FLASH_STACK_WORDS + i] = UINT32_C(0x51a7d35c);
        stack[FLASH_BOTTOM_GUARD + i] = UINT32_C(0x51a7d35c);
    }
    QACTIVE_POST(&storage.super, &start, NULL);
}
