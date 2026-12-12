IMAGE ?= stm32-build
# LR4: EXP=<name> builds an experiment into firmware/build-<name>/ (5.2);
# TICK_HZ=<n> changes the kernel tick, firmware/build[-<name>]-tick<n>/ (5.7).
EXP ?=
TICK_HZ ?=
FW_BUILD = firmware/build$(if $(EXP),-$(EXP))$(if $(TICK_HZ),-tick$(TICK_HZ))
BIN_PATH ?= $(FW_BUILD)/firmware.bin
SERIAL_PORT ?= /dev/ttyACM0
BAUD ?= 115200
# WERROR=1 fails the firmware build on warnings in our own code.
WERROR ?= 0
# CAM_FRAME_LOCK=0 lets tasks preempt a camera frame (LR4 comparison).
CAM_FRAME_LOCK ?= 1

USER_ID := $(shell id -u)
GROUP_ID := $(shell id -g)
DOCKER_USER := $(USER_ID):$(GROUP_ID)

DOCKER_RUN = docker run --rm -v $(CURDIR):/workspace -w /workspace \
	--user $(DOCKER_USER) $(IMAGE)

.PHONY: all image build memory test coverage check-deps clean flash probe monitor

all: build

image:
	docker build -t $(IMAGE) Docker/

build:
	$(DOCKER_RUN) make -C firmware all WERROR=$(WERROR) CAM_FRAME_LOCK=$(CAM_FRAME_LOCK) EXP=$(EXP) TICK_HZ=$(TICK_HZ)

memory: build
	$(DOCKER_RUN) sh tools/mem_report.sh $(FW_BUILD)

test:
	$(DOCKER_RUN) make -C tests test

coverage:
	$(DOCKER_RUN) make -C tests coverage

check-deps:
	$(DOCKER_RUN) sh -c 'sh tools/test_check_deps.sh && sh tools/check_deps.sh firmware'

clean:
	$(DOCKER_RUN) sh -c 'make -C firmware clean && make -C tests clean && rm -rf firmware/build-*'

probe:
	st-info --probe

flash: build
	st-flash --reset write $(BIN_PATH) 0x08000000

monitor:
	picocom -b $(BAUD) --imap lfcrlf $(SERIAL_PORT)
