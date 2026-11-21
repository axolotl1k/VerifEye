IMAGE ?= stm32-build
BIN   ?= firmware/build/firmware.bin
BAUD  ?= 115200
CAMERA_DIAGNOSTIC_COLOR_BARS ?= 0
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
INFERENCE_DIAGNOSTIC ?= 0
INFERENCE_LIVE ?= $(if $(filter 1,$(INFERENCE_DIAGNOSTIC)),0,1)

ifeq ($(OS),Windows_NT)
    USER_FLAG :=
    PORT      ?= COM3
    ST_FLASH  ?= st-flash
    MONITOR   ?= python -m serial.tools.miniterm $(PORT) $(BAUD)
else
    USER_FLAG := --user $(shell id -u):$(shell id -g)
    PORT      ?= /dev/ttyACM0
    ST_FLASH  ?= st-flash
    MONITOR   ?= picocom -b $(BAUD) --imap lfcrlf $(PORT)
endif

.PHONY: all build build-sim flash monitor clean help

all: build

build:
	docker run --rm -v $(CURDIR):/workspace -w /workspace \
	   $(USER_FLAG) $(IMAGE) \
	   make -C firmware all CPU_DCACHE=$(CPU_DCACHE) CPU_ICACHE=$(CPU_ICACHE) INFERENCE_DIAGNOSTIC=$(INFERENCE_DIAGNOSTIC) INFERENCE_LIVE=$(INFERENCE_LIVE) CAMERA_DIAGNOSTIC_COLOR_BARS=$(CAMERA_DIAGNOSTIC_COLOR_BARS)

build-sim:
	docker run --rm -v $(CURDIR):/workspace -w /workspace \
	   $(USER_FLAG) $(IMAGE) \
	   make -C firmware all INSPECTION_SIMULATION=1 INFERENCE_LIVE=0

flash:
	$(ST_FLASH) --reset write $(BIN) 0x08000000

monitor:
	$(MONITOR)

clean:
	docker run --rm -v $(CURDIR):/workspace -w /workspace \
	   $(USER_FLAG) $(IMAGE) \
	   make -C firmware clean

help:
	@echo "Доступні команди:"
	@echo "  make build    - скомпілювати прошивку всередині Docker-образу $(IMAGE)"
	@echo "  make build-sim - зібрати окрему тестову прошивку"
	@echo "  make flash    - прошити $(BIN) на STM32 за адресою 0x08000000"
	@echo "  make monitor  - відкрити UART монітор на порту $(PORT)"
	@echo "  make model-check - один раз розпізнати кадр на STM32 (INFERENCE_LIVE=1)"
	@echo "  make clean    - очистити директорію збірки firmware/build"

# Host-side tests and coverage
include tests/targets.mk

# Static dependency check.
.PHONY: check-architecture
ifeq ($(OS),Windows_NT)
ARCH_PYTHON ?= python
else
ARCH_PYTHON ?= python3
endif
check-architecture:
	$(ARCH_PYTHON) scripts/check_architecture.py

.PHONY: camera-capture
CAMERA_CAPTURE_ARGS ?=
ifneq ($(origin LABEL),undefined)
# Pass user text through the environment so neither make nor the shell evaluates it.
unexport LABEL
camera-capture: private export VERIFEYE_CAPTURE_LABEL := $(value LABEL)
camera-capture: private capture_label_option := --label
endif
camera-capture:
	@$(ARCH_PYTHON) tools/camera_capture.py $(CAMERA_CAPTURE_ARGS) $(capture_label_option)

.PHONY: model-check
MODEL_CHECK_ARGS ?=
model-check:
	@$(ARCH_PYTHON) tools/model_check.py $(MODEL_CHECK_ARGS)
