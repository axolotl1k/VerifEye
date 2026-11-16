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
