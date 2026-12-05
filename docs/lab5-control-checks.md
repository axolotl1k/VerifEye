# VerifEye Lab 5 control handoff

The control branch provides the STOP, ADC, Controller, and Camera active
objects. The integrated profile starts the real Console and Storage active
objects and passes them to the Controller. The control-test profile starts
its own diagnostic peers.
See the [actual statecharts](statecharts/lab5-control.md).

## Build targets

| Command | Firmware |
| --- | --- |
| `make build` | Existing Lab 4 firmware |
| `make build-qpc` | QP/C foundation diagnostic with ADC and Mode IRQ |
| `make build-qpc-control-test` | Real control and inference with temporary ConsoleTest and StorageTest peers |
| `make build-qpc-io-test` | Real UART CLI and LittleFS with a test Controller |
| `make build-qpc-integrated` | Real Controller, ADC, STOP, Camera, UART CLI and LittleFS together |

The integrated image is `firmware/build/lab5-qpc-integrated/firmware-qpc-integrated.bin`.
It boots with the `QP INTEGRATED` banner on USART3. Use the integrated image
for the full inspection cycle and storage checks.

The control test outputs `firmware/build/lab5-qpc-control-test/firmware-qpc-control-test.bin`.
Its ConsoleTest accepts a small set of commands on USART2 and prints measurement
logs on USART3. StorageTest uses volatile RAM only and acknowledges records
after 80 ms. `tune save` returns a storage error in this build. It never changes
LittleFS, existing CSV files, or defect images. `snap` reads the whole leased
frame in chunks and reports a checksum in this diagnostic.

## Bench checks

1. Get `VerifEye QP CONTROL TEST (RAM storage)` on USART2. Run `status`,
   `tasks` and `qstat`. Verify Camera and inference are READY and ADC raw
   values change when the beam is blocked.
2. In MANUAL, use `marker 3` for the test fixture and run `snap` twice.
   Both commands should return a checksum. A second capture needs the
   first Console lease to have been returned. Use `light 50` to check the
   beam at the manual calibration brightness.
3. Run a manual Trigger cycle. Switch to AUTO with a short Mode press.
   Feed the allowed marker and a different marker. Verify that the test
   record says PASS or REJECT, and that REJECT carries RGB565 bytes.
   Check gate return and relay restart after the beam clears.
4. Press Mode during settling, capture, inference and the RAM storage delay.
   Check PG2 drops immediately after STOP qualification and stays off until
   a safe Trigger acknowledgement. Hold the beam blocked in a separate
   cycle and verify one retry followed by `ERR_CONVEYOR_JAM`.
5. Induce a delayed camera completion and verify the Controller ignores the
   result once the request has faulted, then releases the late lease.
   With a delayed Storage reply, verify the Camera buffer stays reserved
   until the reply explicitly reports consumption.
6. After integrating the real peers, repeat the commands with real LittleFS,
   binary frame export and reset persistence. Repeat STOP during an actual
   flash write, S1-S3 and the additional QP/C scenarios from the method sheet.

## Build verification

The legacy image, QP/C bring-up image and live control test image compile and
link in clean Docker builds. The architecture guard passes. The existing host
suite passes 178 C tests and 25 Python tests. Board startup and timing still
need verification on the stand.

## Timing

The existing DWT, STOP and ADC trace points and MEASURE output remain in use.
In the QP/C build, the existing `notify_to_task` field measures a QP event
post to its dispatch in the STOP active object.
The ADC is started every 2 ms. The camera scan and the SCCB recovery sequence
are split into event handlers. The driver still uses HAL cleanup for DCMI/DMA
abort. Measure its worst-case path when injecting a camera fault.
Inference remains one TFLM invocation. Lab 4 already measured about 189 ms
for preprocessing plus inference in the baseline. Collect the actual Lab 5
maximum and queue high-water marks on the board. Stop and ADC have higher
FreeRTOS priorities than Camera. The RAM diagnostic peer gives a timed
reader for lease checks. Real flash behavior is part of joint integration.
