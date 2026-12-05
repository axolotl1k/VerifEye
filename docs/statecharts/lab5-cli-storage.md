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
```

Storage owns the flash and LittleFS handles. A file stream passes its offset
in each request, so it can close the read handle before yielding. While the
pending defect file is open, file commands receive `BUSY`; Console retries
stream reads at the same offset. Only the terminal sort reply releases the
Storage reader's lease. Settings retain the Lab 4 on-disk format and
temporary-file replacement. The mount step leaves an unreadable volume
unformatted.

## Verification and limits

- `make build-qpc-io-test` builds the CLI and real LittleFS with an explicit
  test Controller. The USART3 banner identifies this profile. It keeps the
  motor off and does not perform inspection. The regular `make build` stays
  available for Lab 4.
- The integrated target must replace both of the control branch's RAM peers.
  Verify `echo`, `status`, binary `cat`, `qstat`, settings after reset, and
  STOP during a REJECT write on the board.
- The current LittleFS block-device callbacks are synchronous and can wait
  for the W25Q64 to finish one physical operation. The QP write steps bound
  the application chunk, not the internal erase or sync time. The
  `STORAGE step_max_cycles` field in `qstat` measures that path, including
  higher-priority preemption. This path still needs an asynchronous
  filesystem/flash integration for strict nonblocking RTC compliance.
- Storage clears its local `NO_SPACE` condition after a successful removal.
  The integrated Controller needs a health update or an explicit recovery
  handshake before it can leave that storage fault.
