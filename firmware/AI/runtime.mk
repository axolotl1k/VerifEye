INFERENCE_DIAGNOSTIC ?= 0
INFERENCE_LIVE ?= $(if $(filter 1,$(INFERENCE_DIAGNOSTIC) $(INSPECTION_SIMULATION)),0,1)
ifneq ($(INFERENCE_DIAGNOSTIC),0)
ifneq ($(INFERENCE_DIAGNOSTIC),1)
$(error INFERENCE_DIAGNOSTIC must be 0 or 1)
endif
endif
ifneq ($(INFERENCE_LIVE),0)
ifneq ($(INFERENCE_LIVE),1)
$(error INFERENCE_LIVE must be 0 or 1)
endif
endif

ifneq ($(filter 1,$(INFERENCE_DIAGNOSTIC) $(INFERENCE_LIVE)),)
AI_CC_SRC := $(shell find AI/vendor -name '*.cc')
AI_C_SRC := $(shell find AI/vendor -name '*.c')
AI_OBJECTS := $(AI_CC_SRC:%.cc=$(BUILD_DIR)/%.o) $(AI_C_SRC:%.c=$(BUILD_DIR)/%.o) \
              $(BUILD_DIR)/AI/backend.o $(BUILD_DIR)/AI/bundle.o
ifeq ($(INFERENCE_LIVE),1)
AI_OBJECTS += $(BUILD_DIR)/AI/preprocess.o
endif
AI_CXX := $(patsubst %gcc,%g++,$(CC))
AI_LINK = $(AI_CXX)
# Match the requantization used to generate the optimized host builtin references.
AI_FLAGS = $(MCU) -O2 -g -ffunction-sections -fdata-sections -MD -MP \
           -DCMSIS_NN -DCMSIS_NN_USE_SINGLE_ROUNDING -DTFLITE_SINGLE_ROUNDING=1 \
           -DNDEBUG -DTF_LITE_STRIP_ERROR_STRINGS -DTFLM_REMOVE_VIRTUAL_DELETE \
           -DTF_LITE_DISABLE_X86_NEON -DFLATBUFFERS_LOCALE_INDEPENDENT=0 -DFLATBUFFERS_PREFER_PRINTF=1 \
           -isystem AI/vendor/tflm -isystem AI/vendor/flatbuffers/include -isystem AI/vendor/cmsis_nn/Include
AI_CXXFLAGS = $(AI_FLAGS) -std=c++17 -fno-rtti -fno-exceptions -fno-threadsafe-statics \
              -fno-unwind-tables -fno-asynchronous-unwind-tables
$(BUILD_DIR)/AI/%.o: AI/%.cc AI/runtime.mk
	@mkdir -p $(dir $@)
	$(AI_CXX) $(AI_CXXFLAGS) $(AI_WARN) -c $< -o $@
$(BUILD_DIR)/AI/backend.o $(BUILD_DIR)/AI/preprocess.o: private AI_WARN := -Wall -Wextra -Werror -IPlatform/Inc -IDevices/Inc
$(BUILD_DIR)/AI/%.o: AI/%.c AI/runtime.mk
	@mkdir -p $(dir $@)
	$(CC) $(AI_FLAGS) $(AI_WARN) -std=c17 -c $< -o $@
MODEL_DIR := AI/model
$(BUILD_DIR)/AI/bundle.c: AI/generate_bundle.py $(shell find $(MODEL_DIR) -type f)
	@mkdir -p $(dir $@)
	python3 $< $(MODEL_DIR) $@
$(BUILD_DIR)/AI/bundle.o: $(BUILD_DIR)/AI/bundle.c AI/backend.h $(BUILD_DIR)/inference-mode
	$(CC) $(AI_FLAGS) -Wall -Wextra -Werror -DINFERENCE_DIAGNOSTIC=$(INFERENCE_DIAGNOSTIC) -IAI -IPlatform/Inc -IDevices/Inc -c $< -o $@
-include $(AI_OBJECTS:.o=.d)
endif

AI_LINK ?= $(CC)
INFERENCE_OBJECTS := $(addprefix $(BUILD_DIR)/,app.o camera_work.o freertos_startup.o inspection_services.o inference_diagnostic.o platform_inference.o platform_monitor.o)
$(INFERENCE_OBJECTS): private CFLAGS += -DINFERENCE_DIAGNOSTIC=$(INFERENCE_DIAGNOSTIC) -DINFERENCE_LIVE=$(INFERENCE_LIVE)
$(INFERENCE_OBJECTS): AI/runtime.mk $(BUILD_DIR)/inference-mode
.PHONY: inference-mode-check
$(BUILD_DIR)/inference-mode: inference-mode-check | $(BUILD_DIR)
	@printf '%s\n' '$(INFERENCE_DIAGNOSTIC) $(INFERENCE_LIVE)' | cmp -s - $@ || printf '%s\n' '$(INFERENCE_DIAGNOSTIC) $(INFERENCE_LIVE)' > $@
