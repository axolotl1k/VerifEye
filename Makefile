IMAGE ?= stm32-build
BIN   ?= firmware/build/firmware.bin
BAUD  ?= 115200
CAMERA_DIAGNOSTIC_COLOR_BARS ?= 0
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

.PHONY: all build build-sim build-qpc build-qpc-control-test build-qpc-io-test build-qpc-integrated flash monitor clean help

all: build

build:
	docker run --rm -v $(CURDIR):/workspace -w /workspace \
	   $(USER_FLAG) $(IMAGE) \
	   make -C firmware all INFERENCE_DIAGNOSTIC=$(INFERENCE_DIAGNOSTIC) INFERENCE_LIVE=$(INFERENCE_LIVE) CAMERA_DIAGNOSTIC_COLOR_BARS=$(CAMERA_DIAGNOSTIC_COLOR_BARS)

build-sim:
	docker run --rm -v $(CURDIR):/workspace -w /workspace \
	   $(USER_FLAG) $(IMAGE) \
	   make -C firmware all INSPECTION_SIMULATION=1 INFERENCE_LIVE=0

build-qpc:
	docker run --rm -v $(CURDIR):/workspace -w /workspace \
	   $(USER_FLAG) $(IMAGE) \
	   make -C firmware all LAB5_QPC_BRINGUP=1 INFERENCE_LIVE=0

build-qpc-io-test:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(USER_FLAG) $(IMAGE) \
	   make -C firmware all LAB5_QPC_IO_TEST=1 INFERENCE_LIVE=0

build-qpc-control-test:
	docker run --rm -v $(CURDIR):/workspace -w /workspace \
	   $(USER_FLAG) $(IMAGE) \
	   make -C firmware all LAB5_QPC_CONTROL_TEST=1 INFERENCE_LIVE=1

build-qpc-integrated:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(USER_FLAG) $(IMAGE) \
	   make -C firmware all LAB5_QPC_INTEGRATED=1 INFERENCE_LIVE=1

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
	@echo "  make build-qpc-integrated - зібрати повну прошивку ЛР5"
	@echo "  make build-sim - зібрати окрему тестову прошивку"
	@echo "  make flash    - прошити $(BIN) на STM32 за адресою 0x08000000"
	@echo "  make monitor  - відкрити UART монітор на порту $(PORT)"
	@echo "  make model-check - один раз розпізнати кадр на STM32 (INFERENCE_LIVE=1)"
	@echo "  make measure SCENARIO=S3 PORT=COM5 LOG_PORT=COM3 - запустити заміри S1, S2 або S3"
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

.PHONY: measure
SCENARIO ?= S1
MEASURE_SECONDS ?= 30
MEASURE_FLOOD_HZ ?= 100
MEASURE_OUT ?=

measure:
	$(if $(strip $(LOG_PORT)),,$(error LOG_PORT must be the ST-LINK COM port))
	@$(ARCH_PYTHON) tools/measure_superloop.py "$(SCENARIO)" --cli "$(PORT)" --log "$(LOG_PORT)" \
	   --seconds "$(MEASURE_SECONDS)" --flood-hz "$(MEASURE_FLOOD_HZ)" $(if $(strip $(MEASURE_OUT)),--out "$(MEASURE_OUT)")
