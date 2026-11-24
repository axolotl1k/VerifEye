# Custom source files. Kept outside the CubeMX-generated Makefile.
.DEFAULT_GOAL := all

OWN_C_SOURCES := $(wildcard Platform/Src/*.c) \
                 $(wildcard Devices/Src/*.c) \
                 $(wildcard App/Src/*.c)

ifeq ($(INSPECTION_SIMULATION),1)
override BUILD_DIR := build/inspection-sim
override TARGET := firmware-sim
OWN_C_SOURCES := $(filter-out App/Src/inspection_services.c,$(OWN_C_SOURCES)) TestSupport/inspection_simulation.c
C_DEFS += -DINSPECTION_SIMULATION
endif

C_SOURCES += $(OWN_C_SOURCES)
C_SOURCES += ThirdParty/littlefs/lfs.c ThirdParty/littlefs/lfs_util.c
C_DEFS += -DLFS_NO_MALLOC -DLFS_NO_DEBUG -DLFS_NO_WARN -DLFS_NO_ERROR

C_INCLUDES += \
-IPlatform/Inc \
-IDevices/Inc \
-IApp/Inc
C_INCLUDES += -IThirdParty/littlefs

# Only project-owned code gets extra warnings and warnings-as-errors.
OWN_OBJECTS := $(addprefix $(BUILD_DIR)/,$(notdir $(OWN_C_SOURCES:.c=.o)))
$(OWN_OBJECTS): private CFLAGS += -Wall -Wextra -Werror
$(OWN_OBJECTS): project.mk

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

CPU_DCACHE ?= 0
ifneq ($(CPU_DCACHE),0)
ifneq ($(CPU_DCACHE),1)
$(error CPU_DCACHE must be 0 or 1)
endif
endif
CPU_ICACHE ?= 0
ifneq ($(CPU_ICACHE),0)
ifneq ($(CPU_ICACHE),1)
$(error CPU_ICACHE must be 0 or 1)
endif
endif
$(BUILD_DIR)/main.o: private CFLAGS += -DCPU_ICACHE=$(CPU_ICACHE) -DCPU_DCACHE=$(CPU_DCACHE)
$(BUILD_DIR)/main.o: $(BUILD_DIR)/cpu-cache-mode
.PHONY: cpu-cache-mode-check
$(BUILD_DIR)/cpu-cache-mode: cpu-cache-mode-check | $(BUILD_DIR)
	@printf '%s\n' '$(CPU_ICACHE) $(CPU_DCACHE)' | cmp -s - $@ || printf '%s\n' '$(CPU_ICACHE) $(CPU_DCACHE)' > $@

include AI/runtime.mk
