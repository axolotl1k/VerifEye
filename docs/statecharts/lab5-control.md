# VerifEye Lab 5 control statecharts

These charts describe the real control active objects in the separate
`build-qpc-control-test` image. Priorities are the actual QP/C and FreeRTOS
task priorities for this image.

| Active object | Priority | Owner |
| --- | ---: | --- |
| STOP | 6 | Motor relay, button debounce and STOP latch |
| ADC | 5 | ADC1 and the acquisition interval |
| Controller | 4 | Inspection state, tuning, LED, light, gate, and frame handoff |
| ConsoleTest | 3 | Diagnostic USART2 sessions and measurement output on USART3 |
| StorageTest | 2 | Diagnostic RAM acknowledgements |
| Camera | 1 | OV5640, DCMI/DMA, inference and the single RGB565 buffer |

## Controller

```mermaid
stateDiagram-v2
    [*] --> ctrl_boot
    ctrl_boot --> ctrl_idle: QP_STORAGE_REPLY_SIG / QP_CAM_READY_SIG / QP_ADC_SAMPLE_SIG [ready]
    ctrl_idle --> ctrl_snapshot: QP_COMMAND_REQUEST_SIG [SNAP in MANUAL]
    ctrl_snapshot --> ctrl_idle: QP_CAMERA_REPLY_SIG [capture failed or release confirmed]
    ctrl_idle --> ctrl_settling: QP_OPERATOR_SIG [MANUAL Trigger]
    ctrl_idle --> ctrl_settling: QP_ADC_SAMPLE_SIG [AUTO, blocked again after confirmation interval] / motor off
    state ctrl_active {
        ctrl_settling --> ctrl_capturing: QP_CTRL_PHASE_SIG [light settled and beam known]
        ctrl_capturing --> ctrl_recovering: QP_CAMERA_REPLY_SIG [uniform frame, first retry]
        ctrl_recovering --> ctrl_settling: QP_CAMERA_REPLY_SIG [recovery complete]
        ctrl_capturing --> ctrl_inference: QP_CAMERA_REPLY_SIG [valid RGB565 lease]
        ctrl_inference --> ctrl_sorting: QP_CAMERA_REPLY_SIG [prediction valid]
        ctrl_sorting --> ctrl_sorting: QP_CTRL_PHASE_SIG / QP_ADC_SAMPLE_SIG / QP_STORAGE_REPLY_SIG
    }
    ctrl_sorting --> ctrl_idle: QP_CAMERA_REPLY_SIG / QP_ADC_SAMPLE_SIG / QP_CTRL_PHASE_SIG [gate neutral, logged and released]
    ctrl_active --> ctrl_fault: QP_MOTOR_STATE_SIG [STOP latched]
    ctrl_active --> ctrl_fault: QP_CTRL_PHASE_SIG / QP_ADC_SAMPLE_SIG [timeout or fault]
    ctrl_idle --> ctrl_fault: QP_MOTOR_STATE_SIG [STOP latched]
    ctrl_snapshot --> ctrl_fault: QP_MOTOR_STATE_SIG [STOP latched]
    ctrl_fault --> ctrl_fault: QP_STORAGE_REPLY_SIG / QP_CAMERA_REPLY_SIG / QP_FRAME_CONSUMED_SIG [drain owners]
    ctrl_fault --> ctrl_idle: QP_OPERATOR_SIG [Trigger and safe] / QP_MOTOR_STATE_SIG [STOP acknowledgement]
```

`ctrl_root` handles common command replies, readiness and late camera replies.
A late capture with a granted lease is released without using the classification
result. In `ctrl_fault`, a timeout never releases an external reader's lease.
The Controller waits for its matching consume or storage completion message,
then asks Camera to release the buffer.

## STOP and ADC

```mermaid
stateDiagram-v2
    [*] --> safety_armed
    state safety_active {
        safety_armed --> safety_latched: QP_MODE_DEBOUNCE_SIG / QP_MODE_HOLD_SIG / QP_MOTION_ACTIVE_SIG [STOP condition]
        safety_latched --> safety_armed: QP_MOTOR_REQUEST_SIG [ACK with current generation, Mode released]
        safety_latched --> safety_latched: QP_MOTOR_REQUEST_SIG [enable rejected]
    }
```

```mermaid
stateDiagram-v2
    [*] --> adc_idle
    adc_idle --> adc_idle: QP_ADC_START_SIG [arm periodic conversion slot]
    adc_idle --> adc_waiting: QP_ADC_SLOT_SIG
    adc_waiting --> adc_idle: QP_ADC_DONE_SIG [matching conversion generation]
    adc_waiting --> adc_waiting: QP_ADC_DONE_SIG [old generation ignored]
    adc_waiting --> adc_waiting: QP_ADC_SLOT_SIG [timeout, report invalid, start next]
```

A qualified short Mode release in idle sends `QP_OPERATOR_SIG` to toggle mode.
A qualified Mode press during motion latches STOP. In idle, holding Mode for
800 ms also latches STOP. Acknowledgement advances the arm generation again,
so a queued enable from before either edge cannot rearm the relay.

## Camera

```mermaid
stateDiagram-v2
    [*] --> camera_available
    state camera_live {
        camera_capturing --> camera_checking: QP_CAM_IRQ_SIG / QP_CAM_STABILIZE_SIG [complete frame]
        camera_checking --> camera_checking: QP_CAM_CHECK_SIG [more rows]
        camera_configuring --> camera_configuring: QP_CAM_SCCB_DONE_SIG / QP_CAM_TIMEOUT_SIG [next register or settle]
    }
    camera_available --> camera_capturing: QP_CAMERA_REQUEST_SIG [CAPTURE]
    camera_capturing --> camera_available: QP_CANCEL_SIG / QP_CAM_TIMEOUT_SIG / QP_CAM_IRQ_SIG [canceled, timed out or failed]
    camera_checking --> camera_available: QP_CANCEL_SIG [canceled before lease grant]
    camera_checking --> camera_leased: QP_CAM_CHECK_SIG [frame classified as uniform or nonuniform]
    camera_leased --> camera_leased: QP_CAMERA_REQUEST_SIG [INFER with matching lease]
    camera_leased --> camera_available: QP_CAMERA_REQUEST_SIG [RELEASE with matching lease]
    camera_available --> camera_configuring: QP_CAMERA_REQUEST_SIG [RECOVER]
    camera_configuring --> camera_available: QP_CAM_SCCB_DONE_SIG / QP_CAM_TIMEOUT_SIG / QP_CANCEL_SIG [terminal]
```

`camera_live` rejects conflicting requests as busy. Capture completion uses
DCMI/DMA events. During recovery each SCCB register transfer completes through
I2C interrupts. Sensor reset/exposure delays use time events. Uniform-frame
checks handle at most eight rows per dispatch. The TensorFlow Lite Micro
invocation is one preemptible call in the low-priority Camera task. STOP and
ADC can run while it is in progress.

## STOP while Camera or Storage owns a frame

```mermaid
sequenceDiagram
    participant ISR as Mode EXTI
    participant S as STOP
    participant C as Controller
    participant K as Camera
    participant F as Storage
    alt Camera still working
        C->>K: QP_CAMERA_REQUEST_SIG (INFER, lease)
    else Storage already reading
        C->>F: QP_STORAGE_REQUEST_SIG (SORT, lease)
    end
    ISR->>S: QP_BUTTON_EDGE_SIG
    S->>S: QP_MODE_DEBOUNCE_SIG, latch and drop PG2
    S->>C: QP_MOTOR_STATE_SIG (latched)
    alt Camera request still pending
        C->>K: QP_CANCEL_SIG (request ID)
        K-->>C: QP_CAMERA_REPLY_SIG (terminal, same ID)
    else Storage still reading
        F-->>C: QP_STORAGE_REPLY_SIG (consumed lease ID)
    end
    C->>K: QP_CAMERA_REQUEST_SIG (RELEASE, lease)
    K-->>C: QP_CAMERA_REPLY_SIG (release confirmed)
```

The diagram specifies event order. Bench traces still need to establish the
actual STOP delay and preemption intervals.
