# Lab 5 Console and LittleFS

`qp_io_start(controller)` starts both active objects after the shared QP/C
pool is initialized. The integrated board starts the Controller with
`qp_controller_start(qp_console_ao, qp_storage_ao)` before `QF_run()`.
Both active objects own their stacks, queues and state. Filesystem CLI
messages have a private static pool, separate from the shared control pool.

## Console

```mermaid
stateDiagram-v2
    [*] --> console_ready
    console_ready --> console_controller: QP_IO_UART_SIG or QP_IO_TIMER_SIG / Controller command
    console_ready --> console_filesystem: QP_IO_UART_SIG or QP_IO_TIMER_SIG / file command
    console_ready --> console_transmitting: QP_IO_START_SIG or local response
    console_controller --> console_filesystem: QP_COMMAND_REPLY_SIG / status or confirmed format
    console_controller --> console_controller: QP_COMMAND_REPLY_SIG / valid gate range
    console_controller --> console_transmitting: QP_COMMAND_REPLY_SIG / result or leased snap
    console_filesystem --> console_filesystem: QP_IO_TIMER_SIG / retry a busy stream
    console_filesystem --> console_transmitting: QP_IO_FS_REPLY_SIG / file chunk or result
    console_transmitting --> console_filesystem: UART transfer complete / next stream chunk
    console_transmitting --> console_transmitting: UART transfer complete / next snapshot row
    console_transmitting --> console_ready: prompt sent, no line queued
```

On entry to `console_transmitting`, UART interrupt transmission takes a
reference to Console's output buffer until completion or abort. Console
serializes commands but the UART receive driver keeps collecting complete
lines. A one-shot time event backs up UART notifications and handles timeouts.
Transaction IDs protect against stale replies. A late leased snapshot gets a
`QP_FRAME_CONSUMED_SIG` even when its command has timed out.

## LittleFS

```mermaid
stateDiagram-v2
    [*] --> storage_ready
    storage_ready --> storage_ready: QP_IO_START_SIG / mount
    storage_ready --> storage_ready: QP_STORAGE_REQUEST_SIG / settings, remount, or log-only record
    storage_ready --> storage_ready: QP_IO_FS_REQUEST_SIG / one filesystem operation
    storage_ready --> storage_writing: QP_STORAGE_REQUEST_SIG / start pending defect file
    storage_writing --> storage_writing: QP_IO_WRITE_STEP_SIG / write up to 256 bytes
    storage_writing --> storage_ready: QP_IO_WRITE_STEP_SIG / publish and log, or report error
    storage_writing --> storage_ready: QP_CANCEL_SIG / cancel matching request and release frame
    storage_ready --> storage_ready: QP_IO_FLASH_RESUME_SIG / continue suspended LittleFS call
    storage_writing --> storage_writing: QP_IO_FLASH_RESUME_SIG / continue suspended write step
```

Storage owns the flash and LittleFS handles. Each stream request carries its
offset and closes its read handle before returning. Storage defers Controller
requests while a LittleFS call is suspended or the pending defect file is
open. File commands receive `BUSY` during that interval. Console retries
stream reads at the same offset. The terminal sort reply releases the storage
reader's lease. Atomic settings replacement and failure reporting use the
existing Lab 4 media format.

LittleFS calls run on the lower segment of the Storage task's own static
stack. The W25Q64 ready callback arms a one-shot time event and saves that
continuation. Storage returns to its normal event queue. The timer resumes
the saved call on the same task. A time-budget check can also yield after a
complete SPI command. The block device returns success to LittleFS once the
flash reports that the command has completed. Short SPI transfers still use
HAL polling with a 2 ms timeout for this profile.

After a successful removal or an explicit format following `NO_SPACE`,
Storage estimates free blocks with `lfs_fs_size` and reserves enough blocks
for a QVGA frame plus metadata. If that estimate passes, Storage sends
`QP_STORAGE_HEALTH_SIG`. The Controller clears its cached storage error,
finishes the pending fault log and waits for Trigger under the same safe beam
and mechanism conditions used for other fault acknowledgements.

## Verification and limits

- `make build-qpc-io-test` builds the CLI and real LittleFS with an explicit
  test Controller. The USART3 banner identifies this profile. It keeps the
  motor off and does not perform inspection. The regular `make build` stays
  available for Lab 4.
- `make build-qpc-integrated` uses the live Controller and both production
  I/O active objects. Verify `echo`, `status`, binary `cat`, `qstat`,
  settings after reset, and STOP during a REJECT write on the board.
- Use `qstat` and its `STORAGE step_max_cycles` field during a REJECT write,
  filesystem sync and fault handling. It measures execution slices, including
  higher-priority preemption, and excludes the intervals between resume
  events. Record stack usage and relay response on the actual board.
- To verify recovery, fill flash, confirm `ERR_STORAGE`, and remove enough
  saved frames. Verify that an insufficient deletion leaves `NO_SPACE`.
  After recovery, verify that the relay waits for Trigger and that the next
  REJECT creates a valid image and CSV row.
- `tools/test_qp_flash_context.py` takes the compiled `qp_io_bsp.o` and uses
  Unicorn to exercise Cortex-M7 thread-mode PSP switches and their
  callee-saved core and VFP registers.
