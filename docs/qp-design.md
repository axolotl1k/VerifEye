# Lab 5 QP/C foundation

The Lab 5 branch starts at `14205bb1de171df820cd199b9a008a609cb8c0d0`.
The measured Lab 4 reference is `b1c05390fca4753c0baafef8341091b1df04a669`.
The changes between those revisions are documentation only.

## Build and handoff

```powershell
git submodule update --init firmware/Middlewares/qpc
make build-qpc
```

The separate firmware image is `firmware/build/lab5-qpc/firmware-qpc.bin`.
The pinned library is QP/C v8.1.6 (`1a078e8ff21e36ab7c3a2b98a09e43712f18ec9e`),
under GPL-3.0-or-later or a commercial Quantum Leaps license. The build uses
its FreeRTOS port with the existing kernel V11.2.0 and a 1 kHz tick. Legacy
`make build` still builds the Lab 4 application. The QP image is diagnostic:
it runs only a static `QPBringup` active object, keeps the relay off, and does
not mount LittleFS, expose a CLI or perform inspection. No production result
is simulated. The diagnostic AO uses bounded polling to emit short USART3
messages. It must be removed when the actual AO startup replaces it.

On a board, USART3 at 115200 8N1 should print `QP BRINGUP 8.1.6 FreeRTOS V11.2.0`,
then `QP BRINGUP TIMER OK`. Pressing or releasing Mode should subsequently
give `QP BRINGUP MODE_EDGE`. The QP/C target is created before enabling EXTI,
with the edge posted via FromISR. Tick events use the rate-0 QP/C FromISR
hook. DWT and the Lab 4 FreeRTOS measurement hooks remain in the build.
QP faults stop the relay, report a module and ID on USART3 and reset.

Both implementation branches should start at the foundation commit containing
this guide and `firmware/QP/Inc/qp_events.h`. The actual port uses byte sizes
for `QActive_start` stacks. Use `sizeof(stack)` with a static `StackType_t`
array. With no high-byte override in the priority spec, the FreeRTOS task
priority equals the QP priority plus `tskIDLE_PRIORITY`. Six AO slots fit
FreeRTOS priorities 1 through 6, leaving priority 0 for IDLE. Final priorities,
queue lengths and pool reserves must be checked with the integrated build.

## Event contracts

Every event starts with `QEvt`. The ARM build sizes below include that header. Total message size is `sizeof` of the
listed event type on the target. Allocate from the static event pool and copy
small data by value. After posting, ownership of the event itself follows
QP/C. Do not retain an event pointer after a handler returns. Any transferred
frame view has a separate lifetime. Each producer assigns a nonzero request ID
unique among its outstanding requests. Reserve ID zero for unsolicited state.
Match both the request ID and operation before applying a reply.

| Path | Signal and event type | Contract |
| --- | --- | --- |
| ADC to subscribers | `QP_ADC_SAMPLE_SIG` / `qp_adc_sample_evt_t` (20 B) | Publish the sampled value, validity and timestamps by value at the Lab 4 period of 2 ms. A receiver must detect stale samples. |
| Console to Controller | `QP_COMMAND_REQUEST_SIG` / `qp_command_request_evt_t` (24 B) | Console parses into a typed request. Controller owns guards, marker policy, tuning, gate and light. Console encodes `marker off` as a zero allowed-marker mask and a single class as its bit. `status` and stats reads use snapshots. `tune` edits require quiescent MANUAL, according to the current CLI. |
| Controller to Console | `QP_COMMAND_REPLY_SIG` / `qp_command_reply_evt_t` (72 B) | Reply with the same ID and a result, status, tuning, metrics or frame view. `snap` returns a leased view for bounded ASCII streaming. Console completes the prompt after the stream finishes. Filesystem and UART statistics for `status` and `stats` come from their respective owners. |
| Controller to Storage | `QP_STORAGE_REQUEST_SIG` / `qp_storage_request_evt_t` (100 B) | Sort, remount, load or save. Copy the sort record and validated settings by value. A load request includes the default snapshot for decoding the stored fields. A sort can include a read-only defect view, with a zero lease ID when there is no frame. |
| Storage to Controller | `QP_STORAGE_REPLY_SIG` / `qp_storage_reply_evt_t` (92 B) | Report the definitive result and pertinent storage timings. A sort reply includes the lease ID after Storage has finished reading, even on error. For a settings load, return the decoded snapshot with `STORAGE_OK` or a failure such as `STORAGE_NOT_FOUND` or `STORAGE_INVALID`. |
| Controller and Camera | `QP_CAMERA_REQUEST_SIG` / `qp_camera_request_evt_t` (20 B) and `QP_CAMERA_REPLY_SIG` / `qp_camera_reply_evt_t` (64 B) | Capture grants a lease on success and reports whether the frame was uniform. Infer and release require the current lease ID. A request for another capture while the buffer is in use returns BUSY. Recovery must keep the buffer valid until it is released. A terminal reply echoes the operation and request ID. |
| Console to Controller | `QP_FRAME_CONSUMED_SIG` / `qp_frame_consumed_evt_t` (20 B) | Send after the last read of a `snap` view on completion, error or cancellation. Echo the command ID and lease ID. |
| Controller to Camera or Storage | `QP_CANCEL_SIG` / `qp_cancel_evt_t` (12 B) | Advisory cancellation identifies the original request. The resource owner still sends exactly one terminal reply for that request. An operation that already finished keeps its original result. |
| Controller and STOP | `QP_MOTOR_REQUEST_SIG` / `qp_motor_request_evt_t` (20 B) and `QP_MOTOR_STATE_SIG` / `qp_motor_state_evt_t` (28 B) | STOP owns the relay. An enable request is denied while STOP is latched. Apply STOP ahead of ordinary motion requests. Advance the arm generation on latch and acknowledgement. Accept an enable only when its generation matches the current, unlatched state. Report actual motor and latch state, using ID zero for spontaneous changes. |

Use a single outstanding camera request per Controller and a single leased
RGB565 buffer behind Camera. Camera grants a nonzero lease ID and immutable
descriptor. Controller is responsible for returning it and may lend the view
to one downstream reader at a time. Controller can release after the last
reader's terminal result. A timeout or cancellation alone cannot return it.
If a late capture succeeds, discard its result for sorting but release the
returned lease explicitly. Reject stale control replies independently of
lease cleanup. If a consumer enqueue fails, that consumer never received the
view, so Controller still owns cleanup and must not wait for that reply.
A rejected cancellation, release or critical reply needs retry or a
safe fault path. It must not be silently dropped.

Start the settings handshake with a Storage load request. Controller validates
the result and uses the existing defaults if it is missing or invalid. For
`tune save`, Controller checks MANUAL and quiescence, captures the validated
config, then asks Storage to persist that snapshot with the existing atomic
save path. Console receives success only after Storage confirms it. Storage
owns the on-disk format. Storage directory/file jobs and their streaming
prototypes are local to Console/Storage and may use additional signals agreed
between the owners.

On a full command or noncritical stream queue, apply backpressure and count
losses. Before accepting an operation that transfers a frame, reserve room
for its terminal reply or maintain a retriable completion in the owner.
STOP must be able to force the output off despite queue saturation. The
diagnostic Mode-edge event is intentionally droppable, with a counter, and
is not the STOP event for the integrated build.

## UART and diagnostics

Console will own runtime USART2 TX and parse the existing command protocol.
USART3 is for startup and measurement logs. Choose one runtime writer for
USART3 and route measurements to it. Keep the existing `MEASURE` fields,
timestamps, DWT markers and host parser formats. No runtime measurement
protocol is emulated in the diagnostic image.

`qp_diagnostics.h` exposes queue and pool snapshots for `qstat`. Register
each AO after start and before enabling its producers. The hooks look at
the successful task/ISR send paths before enqueue and count one additional
event, including when the enqueue fills the queue. The single starter pool
has 24 blocks of 100 bytes for the current event types. Its free and
low-water counts use QP/C APIs. Console must also report parser, UART and
producer-level loss counters. Revisit queue/pool capacities with the real AO
workloads before using them in production.

## Foundation verification

The QP bring-up image and the regular live-inference image both compile and
link in clean Docker builds. The existing layer architecture check passes.
The QP image retains the static AO start, tick hook, Mode interrupt route and
queue trace hook. Board startup and button behavior still need an on-target
check.

See the [control implementation handoff](lab5-control-checks.md) for the separate bench image and the current statecharts.

## Joint verification

Once both implementations are integrated, verify PASS, REJECT and binary
export, settings after reset, and STOP while flash is active. Reuse S1–S3 and
run the additional scenarios in sections 9.2–9.3 of the methodology.
Document actual statecharts, timings, lost events and peak allocations. Use
a separate diagnostic build for the controlled mutex-versus-owner comparison:
the production Lab 4 Storage worker already owned LittleFS.
