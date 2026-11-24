# Run from repository root: make -f tests/Makefile test
HOST_CC ?= gcc
HOST_GCOV ?= gcov
ifeq ($(OS),Windows_NT)
HOST_PYTHON ?= python
else
HOST_PYTHON ?= python3
endif
UNITY_DIR ?= tests/vendor/Unity
HOST_BUILD := tests/build
COVERAGE_DIR := $(HOST_BUILD)/coverage
COVERAGE_MIN_LINES := 90
COVERAGE_MIN_BRANCHES := 80
GCOVR := $(HOST_PYTHON) -m gcovr

.PHONY: test test-storage coverage clean-host
test:
	$(HOST_PYTHON) tools/test_host.py --cc "$(HOST_CC)" --unity "$(UNITY_DIR)"

test-storage:
	$(HOST_PYTHON) tools/test_storage.py --cc "$(HOST_CC)"

coverage: test
	$(HOST_PYTHON) -c "from pathlib import Path; Path('$(COVERAGE_DIR)').mkdir(parents=True, exist_ok=True)"
	$(GCOVR) --root . --gcov-executable "$(HOST_GCOV)" $(HOST_BUILD) \
	    --filter "firmware/Devices/Src/.*" --filter "firmware/App/Src/.*" \
	    --filter "firmware/Platform/Src/platform_storage.c" \
	    --html-details $(COVERAGE_DIR)/index.html \
	    --json $(COVERAGE_DIR)/coverage.json \
	    --json-summary $(COVERAGE_DIR)/summary.json --print-summary
	$(GCOVR) --root . --add-tracefile $(COVERAGE_DIR)/coverage.json \
	    --filter "firmware/Devices/Src/.*" \
	    --fail-under-line $(COVERAGE_MIN_LINES) --fail-under-branch $(COVERAGE_MIN_BRANCHES) --print-summary
	$(GCOVR) --root . --add-tracefile $(COVERAGE_DIR)/coverage.json \
	    --filter "firmware/App/Src/.*" \
	    --fail-under-line $(COVERAGE_MIN_LINES) --fail-under-branch $(COVERAGE_MIN_BRANCHES) --print-summary

clean-host:
	$(HOST_PYTHON) -c "import shutil; shutil.rmtree('$(HOST_BUILD)', ignore_errors=True)"
