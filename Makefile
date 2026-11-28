IMAGE ?= stm32-build
BIN_PATH ?= firmware/build/firmware.bin
SERIAL_PORT ?= /dev/ttyACM0
BAUD ?= 115200

USER_ID := $(shell id -u)
GROUP_ID := $(shell id -g)
DOCKER_USER := $(USER_ID):$(GROUP_ID)

.PHONY: all build clean flash probe monitor

all: build

build:
	docker run --rm -v $(PWD):/workspace -w /workspace \
		--user $(DOCKER_USER) $(IMAGE) \
		make -C firmware all

clean:
	docker run --rm -v $(PWD):/workspace -w /workspace \
		--user $(DOCKER_USER) $(IMAGE) \
		make -C firmware clean

probe:
	st-info --probe

flash: build
	st-flash --reset write $(BIN_PATH) 0x08000000

monitor:
	picocom -b $(BAUD) --imap lfcrlf $(SERIAL_PORT)
