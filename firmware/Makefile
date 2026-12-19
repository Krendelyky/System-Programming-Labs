# Firmware build for STM32F411RE (NUCLEO-F411RE).
#
# Maintained by hand. STM32CubeMX overwrites this file when it regenerates code
# for the Makefile toolchain: restore it with git afterwards.
#
# Layers: Core/ (CubeMX), Drivers/ (ST vendor), Platform/ (board),
#         Devices/ (sensor drivers), App/ (product logic).

TARGET    = firmware
BUILD_DIR = build

# LR4 experiments (docs/rtos-design.md, "Експерименти"): EXP=<name> adds one
# experiment of Platform/experiments.c to the product and builds into build-<name>/,
# so the normal firmware in build/ is never mixed with it.
EXP ?=
ifneq ($(EXP),)
EXP_DEFS  = -DEXPERIMENT=\"$(EXP)\" -DEXP_$(shell echo '$(EXP)' | tr 'a-z-' 'A-Z_')
BUILD_DIR := $(BUILD_DIR)-$(EXP)
endif

# LR4: TICK_HZ=<n> sets configTICK_RATE_HZ (default 1000 in
# FreeRTOSConfig.h) and builds into build[-<exp>]-tick<n>/.
TICK_HZ ?=
ifneq ($(TICK_HZ),)
EXP_DEFS  += -DconfigTICK_RATE_HZ=$(TICK_HZ)
BUILD_DIR := $(BUILD_DIR)-tick$(TICK_HZ)
endif

DEBUG  = 1
OPT    = -Og
# WERROR=1 turns warnings in our own code into errors (used by CI).
WERROR ?= 0
# CAM_FRAME_LOCK=0 lets tasks preempt a camera frame between lines (LR4 comparison).
CAM_FRAME_LOCK ?= 1

#######################################
# sources
#######################################
# Our code: built with -Wall -Wextra.
OWN_SOURCES = \
Core/Src/main.c \
Core/Src/stm32f4xx_it.c \
Core/Src/stm32f4xx_hal_msp.c \
Core/Src/stm32f4xx_hal_timebase_tim.c \
$(wildcard Platform/*.c) \
$(wildcard Devices/*/*.c) \
$(wildcard App/*.c)

# Vendor code: built with warnings silenced on purpose (we do not edit it).
HAL_DIR = Drivers/STM32F4xx_HAL_Driver
HAL_MODULES = cortex dma gpio i2c rcc rcc_ex spi tim tim_ex uart

VENDOR_SOURCES = \
$(HAL_DIR)/Src/stm32f4xx_hal.c \
$(foreach m,$(HAL_MODULES),$(HAL_DIR)/Src/stm32f4xx_hal_$(m).c) \
Core/Src/system_stm32f4xx.c \
Core/Src/sysmem.c \
Core/Src/syscalls.c

# FreeRTOS-Kernel (LR4): submodule, vendor code too. heap_4: free and coalesce.
RTOS_DIR = Middlewares/FreeRTOS
RTOS_SOURCES = \
$(foreach m,tasks queue list timers event_groups stream_buffer,$(RTOS_DIR)/$(m).c) \
$(RTOS_DIR)/portable/GCC/ARM_CM4F/port.c \
$(RTOS_DIR)/portable/MemMang/heap_4.c
VENDOR_SOURCES += $(RTOS_SOURCES)

# QP/C 8.1.6 (LR5): submodule, vendor code too. Only the QEP/QF sources and the
# FreeRTOS port: qf_actq.c is left out (the port queues events in FreeRTOS
# queues), and so are the built-in kernels src/qv, src/qk, src/qxk.
QPC_DIR = Middlewares/qpc
QPC_MODULES = qep_hsm qep_msm qf_act qf_defer qf_dyn qf_mem qf_ps qf_qact qf_qeq qf_qmact qf_time
QPC_SOURCES = \
$(foreach m,$(QPC_MODULES),$(QPC_DIR)/src/qf/$(m).c) \
$(QPC_DIR)/ports/freertos/qf_port.c
VENDOR_SOURCES += $(QPC_SOURCES)

ASM_SOURCES = startup_stm32f411xe.s

#######################################
# toolchain
#######################################
PREFIX = arm-none-eabi-
ifdef GCC_PATH
TOOL = $(GCC_PATH)/$(PREFIX)
else
TOOL = $(PREFIX)
endif
CC  = $(TOOL)gcc
AS  = $(TOOL)gcc -x assembler-with-cpp
CP  = $(TOOL)objcopy
SZ  = $(TOOL)size
HEX = $(CP) -O ihex
BIN = $(CP) -O binary -S

#######################################
# flags
#######################################
MCU = -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard

C_DEFS = -DUSE_HAL_DRIVER -DSTM32F411xE -DCAM_FRAME_LOCK=$(CAM_FRAME_LOCK) $(EXP_DEFS)

# Vendor headers are -isystem so that they stay quiet inside our code as well.
VENDOR_INCLUDES = \
-isystem $(HAL_DIR)/Inc \
-isystem $(HAL_DIR)/Inc/Legacy \
-isystem Drivers/CMSIS/Device/ST/STM32F4xx/Include \
-isystem Drivers/CMSIS/Include

RTOS_INCLUDES = -isystem $(RTOS_DIR)/include -isystem $(RTOS_DIR)/portable/GCC/ARM_CM4F
QPC_INCLUDES = -isystem $(QPC_DIR)/include -isystem $(QPC_DIR)/ports/freertos

DEVICE_INCLUDES = $(addprefix -I,$(patsubst %/,%,$(sort $(dir $(wildcard Devices/*/*.h)))))

OWN_WARNINGS = -Wall -Wextra
ifeq ($(WERROR), 1)
OWN_WARNINGS += -Werror
endif
VENDOR_WARNINGS = -w

CFLAGS = $(MCU) $(C_DEFS) $(OPT) -fdata-sections -ffunction-sections
ifeq ($(DEBUG), 1)
CFLAGS += -g -gdwarf-2
endif
CFLAGS += -MMD -MP -MF"$(@:%.o=%.d)"

LDSCRIPT = STM32F411xx_FLASH.ld
LIBS     = -lc -lm -lnosys
LDFLAGS  = $(MCU) -specs=nano.specs -T$(LDSCRIPT) $(LIBS) \
           -Wl,-Map=$(BUILD_DIR)/$(TARGET).map,--cref -Wl,--gc-sections \
           -Wl,--print-memory-usage

# LR3: a <file>.su next to every object with the stack frame of each function
# (tools/mem_report.sh lists the largest ones).
STACK_USAGE = -fstack-usage

#######################################
# objects
#######################################
OWN_OBJECTS    = $(addprefix $(BUILD_DIR)/,$(OWN_SOURCES:.c=.o))
VENDOR_OBJECTS = $(addprefix $(BUILD_DIR)/,$(VENDOR_SOURCES:.c=.o))
QPC_OBJECTS    = $(addprefix $(BUILD_DIR)/,$(QPC_SOURCES:.c=.o))
ASM_OBJECTS    = $(addprefix $(BUILD_DIR)/,$(ASM_SOURCES:.s=.o))
OBJECTS        = $(OWN_OBJECTS) $(VENDOR_OBJECTS) $(ASM_OBJECTS)

$(OWN_OBJECTS): WARNINGS = $(OWN_WARNINGS)
$(VENDOR_OBJECTS): WARNINGS = $(VENDOR_WARNINGS)

# Include paths per layer. Devices/ and App/ get no HAL or CMSIS path at all:
# -IPlatform lets them reach bus.h and board.h, while board_config.h and
# bus_hal.h fail to compile there (they need main.h and HAL).
$(VENDOR_OBJECTS): INCLUDES = -ICore/Inc $(VENDOR_INCLUDES) $(RTOS_INCLUDES)
# QP/C reads qp_config.h from App/ and the kernel headers through its port.
$(QPC_OBJECTS): INCLUDES = -ICore/Inc -IApp $(QPC_INCLUDES) $(RTOS_INCLUDES)
$(BUILD_DIR)/Core/%.o: INCLUDES = -ICore/Inc -IPlatform -IApp $(DEVICE_INCLUDES) $(VENDOR_INCLUDES) $(RTOS_INCLUDES) $(QPC_INCLUDES)
$(BUILD_DIR)/Platform/%.o: INCLUDES = -ICore/Inc -IPlatform $(VENDOR_INCLUDES) $(RTOS_INCLUDES) $(QPC_INCLUDES) -idirafter App
$(BUILD_DIR)/Devices/%.o: INCLUDES = $(DEVICE_INCLUDES) -IPlatform
# LR5: App/ reaches the kernel only through qpc.h; qp_port.h pulls in the
# FreeRTOS headers and FreeRTOSConfig.h (Core/Inc, searched last).
$(BUILD_DIR)/App/%.o: INCLUDES = -IApp $(DEVICE_INCLUDES) -IPlatform $(QPC_INCLUDES) $(RTOS_INCLUDES) -idirafter Core/Inc

#######################################
# rules
#######################################
.PHONY: all clean

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin

$(BUILD_DIR)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) -c $(CFLAGS) $(STACK_USAGE) $(WARNINGS) $(INCLUDES) -Wa,-a,-ad,-alms=$(@:.o=.lst) $< -o $@

$(BUILD_DIR)/%.o: %.s Makefile
	@mkdir -p $(@D)
	$(AS) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS) Makefile
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@
	$(SZ) $@

$(BUILD_DIR)/%.hex: $(BUILD_DIR)/%.elf
	$(HEX) $< $@

$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf
	$(BIN) $< $@

clean:
	-rm -fR $(BUILD_DIR)

-include $(OBJECTS:.o=.d)
