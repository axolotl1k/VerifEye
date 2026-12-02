#include "storage_work.h"
#include "platform_perf.h"

#include <stdatomic.h>

typedef enum {
    WORK_IDLE, WORK_CLAIMED, WORK_RECORD, WORK_REMOUNT, WORK_CONSOLE, WORK_DONE, WORK_CONSOLE_DONE
} work_phase_t;

/* App and CLI claim the same slot before publishing a transaction to the worker. */
static _Atomic work_phase_t phase;
static void (*wake_worker)(void);
static void (*wait_for_console)(void);
static storage_sort_record_t row;
static storage_rgb565_frame_t frame;
static bool save_frame;
static void (*console_operation)(void *);
static void *console_argument;
static storage_work_result_t completion;

void storage_work_init(void (*wake)(void), void (*wait)(void))
{
    wake_worker = wake;
    wait_for_console = wait;
    atomic_store(&phase, WORK_IDLE);
}

bool storage_work_busy(void)
{
    return atomic_load(&phase) != WORK_IDLE;
}

bool storage_work_process(void)
{
    const work_phase_t current = atomic_load(&phase);
    if (current == WORK_CONSOLE)
    {
        console_operation(console_argument);
        atomic_store(&phase, WORK_CONSOLE_DONE);
        return true;
    }
    if (current != WORK_RECORD && current != WORK_REMOUNT) { return false; }

    const uint32_t started_ms = platform_perf_ms();
    const uint32_t started_cycles = platform_perf_cycles();
    storage_result_t status;
    if (current == WORK_REMOUNT)
    {
        status = storage_remount();
    }
    else
    {
        status = save_frame ? storage_save_defect(&frame) : STORAGE_OK;
        if (status == STORAGE_OK) { status = storage_append_sort(&row); }
    }
    completion = (storage_work_result_t){
        .status = status, .started_ms = started_ms, .started_cycles = started_cycles,
        .elapsed_ms = platform_perf_ms() - started_ms,
        .elapsed_cycles = platform_perf_cycles() - started_cycles,
    };
    atomic_store(&phase, WORK_DONE);
    return false;
}

static void submit(work_phase_t operation)
{
    atomic_store(&phase, operation);
    if (wake_worker != NULL) { wake_worker(); }
    else { (void)storage_work_process(); }
}

static bool claim(void)
{
    work_phase_t expected = WORK_IDLE;
    return atomic_compare_exchange_strong(&phase, &expected, WORK_CLAIMED);
}

bool storage_work_submit_record(const storage_sort_record_t *record, const storage_rgb565_frame_t *defect)
{
    if (!claim()) { return false; }
    row = *record;
    save_frame = defect != NULL;
    if (save_frame) { frame = *defect; }
    submit(WORK_RECORD);
    return true;
}

bool storage_work_submit_remount(void)
{
    if (!claim()) { return false; }
    submit(WORK_REMOUNT);
    return true;
}

bool storage_work_take_result(storage_work_result_t *result)
{
    if (atomic_load(&phase) != WORK_DONE) { return false; }
    *result = completion;
    atomic_store(&phase, WORK_IDLE);
    return true;
}

bool storage_work_call(void (*operation)(void *), void *argument)
{
    if (!claim()) { return false; }
    console_operation = operation;
    console_argument = argument;
    submit(WORK_CONSOLE);
    while (atomic_load(&phase) != WORK_CONSOLE_DONE) { wait_for_console(); }
    atomic_store(&phase, WORK_IDLE);
    return true;
}
