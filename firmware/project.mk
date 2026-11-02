# Custom source files. Kept outside the CubeMX-generated Makefile.
.DEFAULT_GOAL := all

OWN_C_SOURCES := $(wildcard Platform/Src/*.c) \
                 $(wildcard Devices/Src/*.c) \
                 $(wildcard App/Src/*.c)

C_SOURCES += $(OWN_C_SOURCES)

C_INCLUDES += \
-IPlatform/Inc \
-IDevices/Inc \
-IApp/Inc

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
