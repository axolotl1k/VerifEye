# Custom source files. Kept outside the CubeMX-generated Makefile.
.DEFAULT_GOAL := all

OWN_C_SOURCES := $(wildcard Platform/Src/*.c) \
                 $(wildcard Devices/Src/*.c) \
                 $(wildcard App/Src/*.c) \
                 $(wildcard RTOS/Src/*.c)

ifeq ($(INSPECTION_SIMULATION),1)
override BUILD_DIR := build/inspection-sim
override TARGET := firmware-sim
OWN_C_SOURCES := $(filter-out App/Src/inspection_services.c,$(OWN_C_SOURCES)) TestSupport/inspection_simulation.c
C_DEFS += -DINSPECTION_SIMULATION
endif

QPC_LIVE_CONTROL := $(filter 1,$(LAB5_QPC_CONTROL_TEST) $(LAB5_QPC_INTEGRATED))
QPC_ENABLED := $(filter 1,$(LAB5_QPC_BRINGUP) $(LAB5_QPC_IO_TEST) $(QPC_LIVE_CONTROL))
ifneq ($(QPC_ENABLED),)
ifneq ($(words $(QPC_ENABLED)),1)
$(error Select only one QP/C build target)
endif
INFERENCE_LIVE ?= $(if $(QPC_LIVE_CONTROL),1,0)
ifneq ($(filter 1,$(INSPECTION_SIMULATION) $(INFERENCE_DIAGNOSTIC)),)
$(error QP/C requires the legacy diagnostic and inspection simulation modes to be disabled)
endif
ifneq ($(INFERENCE_LIVE),$(if $(QPC_LIVE_CONTROL),1,0))
$(error Integrated and control-test profiles require INFERENCE_LIVE=1; other QP/C profiles require 0)
endif
ifeq ($(LAB5_QPC_INTEGRATED),1)
override BUILD_DIR := build/lab5-qpc-integrated
override TARGET := firmware-qpc-integrated
C_DEFS += -DVERIFEYE_QPC_INTEGRATED
else ifeq ($(LAB5_QPC_CONTROL_TEST),1)
override BUILD_DIR := build/lab5-qpc-control-test
override TARGET := firmware-qpc-control-test
OWN_C_SOURCES += TestSupport/qp_control_peers.c TestSupport/qp_control_uart_bsp.c
C_DEFS += -DVERIFEYE_QPC_CONTROL_TEST
else ifeq ($(LAB5_QPC_IO_TEST),1)
override BUILD_DIR := build/lab5-qpc-io-test
override TARGET := firmware-qpc-io-test
OWN_C_SOURCES += TestSupport/qp_io_test.c
C_DEFS += -DVERIFEYE_QPC_IO_TEST
else
override BUILD_DIR := build/lab5-qpc
override TARGET := firmware-qpc
endif
OWN_C_SOURCES := $(filter-out RTOS/Src/freertos_startup.c RTOS/Src/freertos_console.c RTOS/Src/freertos_storage.c,$(OWN_C_SOURCES)) \
                 $(wildcard QP/Src/*.c)
ifneq ($(QPC_LIVE_CONTROL),)
C_DEFS += -DVERIFEYE_QPC_LIVE_CONTROL
else
OWN_C_SOURCES := $(filter-out QP/Src/qp_camera.c QP/Src/qp_camera_bsp.c QP/Src/qp_controller.c,$(OWN_C_SOURCES))
endif
ifeq ($(LAB5_QPC_IO_TEST),1)
OWN_C_SOURCES := $(filter-out QP/Src/qp_adc.c QP/Src/qp_adc_bsp.c QP/Src/qp_safety.c QP/Src/qp_safety_bsp.c,$(OWN_C_SOURCES))
endif
C_DEFS += -DVERIFEYE_QPC_BRINGUP
QPC_DIR := Middlewares/qpc
ifeq ($(wildcard $(QPC_DIR)/ports/freertos/qf_port.c),)
$(error QP/C is missing. Run git submodule update --init firmware/Middlewares/qpc from the repository root)
endif
QPC_QF_SOURCES := qep_hsm.c qep_msm.c qf_act.c qf_defer.c qf_dyn.c qf_mem.c qf_ps.c qf_qact.c qf_qeq.c qf_qmact.c qf_time.c
C_SOURCES += $(addprefix $(QPC_DIR)/src/qf/,$(QPC_QF_SOURCES)) $(QPC_DIR)/ports/freertos/qf_port.c
C_INCLUDES += -IQP/Inc -I$(QPC_DIR)/ports/freertos -I$(QPC_DIR)/include
endif

C_SOURCES += $(OWN_C_SOURCES)
C_SOURCES += ThirdParty/littlefs/lfs.c ThirdParty/littlefs/lfs_util.c
C_DEFS += -DLFS_NO_MALLOC -DLFS_NO_DEBUG -DLFS_NO_WARN -DLFS_NO_ERROR

FREERTOS_DIR := Middlewares/FreeRTOS
FREERTOS_PORT := $(FREERTOS_DIR)/portable/GCC/ARM_CM7/r0p1
C_SOURCES += $(wildcard $(FREERTOS_DIR)/*.c) $(FREERTOS_PORT)/port.c
ifeq ($(QPC_ENABLED),)
C_SOURCES += $(FREERTOS_DIR)/portable/MemMang/heap_4.c
endif
C_INCLUDES += -IRTOS/Inc -I$(FREERTOS_DIR)/include -I$(FREERTOS_PORT)

C_INCLUDES += \
-IPlatform/Inc \
-IDevices/Inc \
-IApp/Inc
C_INCLUDES += -IThirdParty/littlefs

# Only project-owned code gets extra warnings and warnings-as-errors.
OWN_OBJECTS := $(addprefix $(BUILD_DIR)/,$(notdir $(OWN_C_SOURCES:.c=.o)))
$(OWN_OBJECTS): private CFLAGS += -Wall -Wextra -Werror
$(OWN_OBJECTS): project.mk
$(OWN_OBJECTS) $(BUILD_DIR)/main.o: private CFLAGS += -fstack-usage
$(BUILD_DIR)/main.o: project.mk
$(BUILD_DIR)/$(TARGET).elf: private LDFLAGS += -Wl,--print-memory-usage

CAMERA_DIAGNOSTIC_COLOR_BARS ?= 0
ifneq ($(CAMERA_DIAGNOSTIC_COLOR_BARS),0)
ifneq ($(CAMERA_DIAGNOSTIC_COLOR_BARS),1)
$(error CAMERA_DIAGNOSTIC_COLOR_BARS must be 0 or 1)
endif
endif
$(BUILD_DIR)/app.o: private CFLAGS += -DCAMERA_DIAGNOSTIC_COLOR_BARS=$(CAMERA_DIAGNOSTIC_COLOR_BARS)
$(BUILD_DIR)/app.o: project.mk $(BUILD_DIR)/camera-mode

# Make does not track command-line flag changes; update only when mode changes.
.PHONY: camera-mode-check
$(BUILD_DIR)/camera-mode: camera-mode-check | $(BUILD_DIR)
	@printf '%s\n' '$(CAMERA_DIAGNOSTIC_COLOR_BARS)' | cmp -s - $@ || printf '%s\n' '$(CAMERA_DIAGNOSTIC_COLOR_BARS)' > $@

include AI/runtime.mk
