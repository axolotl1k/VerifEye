# Run from repository root: make -f tests/Makefile test
HOST_CC ?= gcc
HOST_GCOV ?= gcov
GCOVR := python3 -m gcovr
COVERAGE_DIR = $(HOST_BUILD)/coverage
COVERAGE_MIN_LINES := 90
COVERAGE_MIN_BRANCHES := 80
UNITY_DIR := tests/vendor/Unity
HOST_BUILD := tests/build
HOST_CPPFLAGS := -I$(UNITY_DIR)/src -Ifirmware/Devices/Inc -Ifirmware/App/Inc -Ifirmware/Platform/Inc -Itests/support
HOST_CFLAGS := -std=c11 -O0 -g -Wall -Wextra -Werror --coverage
HOST_LDFLAGS := --coverage
DRIVER_SOURCES := $(wildcard firmware/Devices/Src/*.c)
DRIVER_TEST_SOURCES := tests/test_main.c tests/test_servo.c tests/test_backlight.c tests/test_photoresistor.c tests/test_button.c tests/test_camera.c tests/test_flash.c tests/support/fake_flash.c
DRIVER_OBJECTS := $(patsubst %.c,$(HOST_BUILD)/%.o,$(DRIVER_SOURCES) $(DRIVER_TEST_SOURCES))
APP_OBJECTS := $(HOST_BUILD)/firmware/Devices/Src/button.o $(HOST_BUILD)/firmware/App/Src/app.o $(HOST_BUILD)/tests/test_app.o $(HOST_BUILD)/tests/support/app_fakes.o
BUTTON_EXTI_OBJECTS := $(HOST_BUILD)/firmware/Platform/Src/platform_buttons.o $(HOST_BUILD)/tests/test_button_exti.o $(HOST_BUILD)/firmware/Devices/Src/button.o
UNITY_OBJECT := $(HOST_BUILD)/unity.o
.PHONY: test coverage clean-host check-unity
check-unity:
	@test -f $(UNITY_DIR)/src/unity.c || (echo "Initialize Unity: git submodule update --init --recursive"; exit 1)
$(HOST_BUILD)/%.o: %.c tests/Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CPPFLAGS) $(HOST_CFLAGS) -MMD -MP -c $< -o $@
$(HOST_BUILD)/firmware/App/Src/app.o: firmware/App/Src/app.c tests/Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CPPFLAGS) $(HOST_CFLAGS) -Dprintf=test_printf -Dfflush=test_fflush -MMD -MP -c $< -o $@
$(UNITY_OBJECT): $(UNITY_DIR)/src/unity.c tests/Makefile
	@mkdir -p $(dir $@)
	$(HOST_CC) -I$(UNITY_DIR)/src -std=c11 -O0 -g -c $< -o $@
$(HOST_BUILD)/test_devices: $(DRIVER_OBJECTS) $(UNITY_OBJECT)
	$(HOST_CC) $^ $(HOST_LDFLAGS) -o $@
$(HOST_BUILD)/test_app: $(APP_OBJECTS) $(UNITY_OBJECT)
	$(HOST_CC) $^ $(HOST_LDFLAGS) -o $@
$(HOST_BUILD)/firmware/Platform/Src/platform_buttons.o $(HOST_BUILD)/tests/test_button_exti.o: HOST_CPPFLAGS += -Itests/support/buttons_hal
$(HOST_BUILD)/test_button_exti: $(BUTTON_EXTI_OBJECTS) $(UNITY_OBJECT)
	$(HOST_CC) $^ $(HOST_LDFLAGS) -o $@
test: check-unity $(HOST_BUILD)/test_devices $(HOST_BUILD)/test_app $(HOST_BUILD)/test_button_exti
	@python3 -c "from pathlib import Path; [p.unlink() for p in Path('$(HOST_BUILD)').rglob('*.gcda')]"
	./$(HOST_BUILD)/test_devices
	./$(HOST_BUILD)/test_app
	./$(HOST_BUILD)/test_button_exti
coverage: test
	@mkdir -p $(COVERAGE_DIR)
	$(GCOVR) --root . --gcov-executable $(HOST_GCOV) $(HOST_BUILD) \
	    --filter 'firmware/Devices/Src/.*' --filter 'firmware/App/Src/.*' \
	    --html-details $(COVERAGE_DIR)/index.html \
	    --json $(COVERAGE_DIR)/coverage.json \
	    --json-summary $(COVERAGE_DIR)/summary.json --print-summary
	@echo "Checking Devices coverage thresholds"
	$(GCOVR) --root . --add-tracefile $(COVERAGE_DIR)/coverage.json \
	    --filter 'firmware/Devices/Src/.*' \
	    --fail-under-line $(COVERAGE_MIN_LINES) --fail-under-branch $(COVERAGE_MIN_BRANCHES) --print-summary
	@echo "Checking App coverage thresholds"
	$(GCOVR) --root . --add-tracefile $(COVERAGE_DIR)/coverage.json \
	    --filter 'firmware/App/Src/.*' \
	    --fail-under-line $(COVERAGE_MIN_LINES) --fail-under-branch $(COVERAGE_MIN_BRANCHES) --print-summary
clean-host:
	python3 -c "import shutil; shutil.rmtree('$(HOST_BUILD)', ignore_errors=True)"
-include $(DRIVER_OBJECTS:.o=.d) $(APP_OBJECTS:.o=.d) $(BUTTON_EXTI_OBJECTS:.o=.d)
