INFERENCE_DIAGNOSTIC ?= 0
ifeq ($(INFERENCE_DIAGNOSTIC),1)
AI_CC_SRC := $(shell find AI/vendor -name '*.cc')
AI_C_SRC := $(shell find AI/vendor -name '*.c')
AI_OBJECTS := $(AI_CC_SRC:%.cc=$(BUILD_DIR)/%.o) $(AI_C_SRC:%.c=$(BUILD_DIR)/%.o) \
              $(BUILD_DIR)/AI/backend.o $(BUILD_DIR)/AI/bundle.o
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
$(BUILD_DIR)/AI/backend.o: private AI_WARN := -Wall -Wextra -Werror -IPlatform/Inc
$(BUILD_DIR)/AI/%.o: AI/%.c AI/runtime.mk
	@mkdir -p $(dir $@)
	$(CC) $(AI_FLAGS) -std=c17 -c $< -o $@
MODEL_DIR := AI/model
$(BUILD_DIR)/AI/bundle.c: AI/generate_bundle.py $(shell find $(MODEL_DIR) -type f)
	@mkdir -p $(dir $@)
	python3 $< $(MODEL_DIR) $@
$(BUILD_DIR)/AI/bundle.o: $(BUILD_DIR)/AI/bundle.c AI/backend.h
	$(CC) $(AI_FLAGS) -Wall -Wextra -Werror -IAI -IPlatform/Inc -c $< -o $@
-include $(AI_OBJECTS:.o=.d)
else ifneq ($(INFERENCE_DIAGNOSTIC),0)
$(error INFERENCE_DIAGNOSTIC must be 0 or 1)
endif

AI_LINK ?= $(CC)
INFERENCE_OBJECTS := $(addprefix $(BUILD_DIR)/,app.o inference_diagnostic.o platform_inference.o)
$(INFERENCE_OBJECTS): private CFLAGS += -DINFERENCE_DIAGNOSTIC=$(INFERENCE_DIAGNOSTIC)
$(INFERENCE_OBJECTS): AI/runtime.mk $(BUILD_DIR)/inference-mode
.PHONY: inference-mode-check
$(BUILD_DIR)/inference-mode: inference-mode-check | $(BUILD_DIR)
	@printf '%s\n' '$(INFERENCE_DIAGNOSTIC)' | cmp -s - $@ || printf '%s\n' '$(INFERENCE_DIAGNOSTIC)' > $@
