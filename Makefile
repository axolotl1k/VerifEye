IMAGE ?= stm32-build
PORT  ?= /dev/ttyACM0
BIN   ?= firmware/build/firmware.bin

.PHONY: build flash monitor clean

build:
	docker run --rm -v $(PWD):/workspace -w /workspace \
		--user $(shell id -u):$(shell id -g) $(IMAGE) \
		make -C firmware all

flash:
	st-flash --reset write $(BIN) 0x08000000

monitor:
	picocom -b 115200 --imap lfcrlf $(PORT)

clean:
	docker run --rm -v $(PWD):/workspace -w /workspace \
		--user $(shell id -u):$(shell id -g) $(IMAGE) \
		make -C firmware clean