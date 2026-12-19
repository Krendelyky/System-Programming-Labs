/**
 * @file    board.h
 * @brief   Public, HAL-free API of the board layer (NUCLEO-F411RE stand, LR2).
 *
 * App/ and main.c obtain every bus and line through these getters and hand
 * them to drivers. Nothing here exposes HAL types, so App/ can include it
 * without breaking the dependency rule (App/ must not see stm32f4xx_hal*.h).
 *
 * Which pin / peripheral is behind each getter is defined in exactly one
 * place: board_config.h (mirrors docs/pinout.md and firmware.ioc).
 */
#ifndef PLATFORM_BOARD_H
#define PLATFORM_BOARD_H

#include <stdbool.h>

#include "bus.h"
#include "qpc.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 7-bit I2C addresses on this stand (depend on module straps, so they live here,
 * not in the drivers). App/ passes them to the device init functions. */
#define BOARD_ADDR_LSM303D   0x1Du   /* GY-89 SDO/SA0 = 1 (module pull-up) */
#define BOARD_ADDR_L3GD20    0x6Bu   /* GY-89 SDO/SA0 = 1                  */
#define BOARD_ADDR_BMP180    0x77u   /* fixed by the chip                  */
#define BOARD_ADDR_OV7670    0x21u   /* SCCB: 0x42 write / 0x43 read       */

/** Call once after the CubeMX MX_*_Init() functions. */
void board_init(void);

/** I2C1 @ 100 kHz: GY-89 (LSM303D 0x1D, L3GD20 0x6B, BMP180 0x77) + OV7670 SCCB 0x21.
 *  LR5: no mutex; only its owner, the I2cBus AO, uses it. */
const i2c_bus_t *board_i2c_sensors(void);

/** Frees a held SDA by clocking SCL by hand, sends STOP and re-initialises I2C1.
 *  From the owner of the bus only. */
bus_status_t board_i2c_sensors_reset(void);

/** SPI2 mode 0 @ 10.5 MHz with software CS on PB12: W25Q32 flash.
 *  LR5: no mutex; only its owner, the Journal AO, uses it. */
const spi_dev_t *board_spi_flash(void);

/** SysTick-based millisecond clock. */
const sys_clock_t *board_clock(void);

/** Microseconds since boot (DWT cycle counter), for timing measurements and EVT lines.
 *  Safe in interrupts; must be called at least once every 51 s (CYCCNT wrap). */
uint64_t board_micros(void);

/** Core clock cycles (DWT CYCCNT, wraps every 51 s) and cycles per microsecond:
 * for the intervals too short for board_micros(), such as a context switch. */
uint32_t board_cycles(void);
uint32_t board_cycles_per_us(void);

/** OV7670 control lines. RESET: 0 = in reset. PWDN: 1 = powered down. */
const gpio_line_t *board_cam_reset(void);
const gpio_line_t *board_cam_pwdn(void);

/**
 * Slowest camera clock the frame capture keeps up with: CLKRC = 3 gives
 * PCLK = 16 MHz / 4 / 2 = 2 MHz, one frame every ~0.4 s. The capture polls
 * GPIO (no DCMI on the F411) and loses bytes at a faster PCLK.
 */
#define BOARD_CAM_CLKRC 3u

/** Result of one frame capture. */
typedef struct {
    uint32_t wait_us;        /* from the call to the start of the frame (VSYNC)  */
    uint32_t frame_us;       /* from the start of the frame to its last line     */
    uint16_t lines;          /* HREF pulses seen in the frame (480 expected)     */
    uint16_t bytes_min;      /* PCLK edges per line, min / max (1280 expected)   */
    uint16_t bytes_max;
    uint16_t vsync_glitches; /* VSYNC highs too short for a frame start          */
} board_cam_frame_info_t;

/**
 * One grayscale frame from the OV7670 in its reset format (VGA, YUV422), read
 * by polling the parallel bus. Each scale x scale block of luma samples is
 * averaged: scale 4 -> 160 x 120, scale 2 -> 320 x 240; frame holds
 * (640 / scale) * (480 / scale) bytes. Blocks for up to one frame period
 * waiting for VSYNC plus one frame (0.4 s each at BOARD_CAM_CLKRC), with
 * interrupts masked during every line. info may be NULL.
 * BUS_ERR_TIMEOUT: no frame within 1 s; BUS_ERR_DATA: short frame or missed
 * PCLK edges (a line with other than 1280 bytes).
 */
bus_status_t board_camera_read(uint8_t *frame, size_t len, unsigned scale,
                               board_cam_frame_info_t *info);

/** One 160 x 120 grayscale frame (19200 bytes): board_camera_read() with scale 4. */
bus_status_t board_camera_capture(uint8_t *frame, size_t len);

/**
 * LR5: the start of a frame as an event, so the Camera AO never waits for VSYNC.
 * board_camera_frame_start_to() names who gets sig (a static event); then each
 * board_camera_wait_frame(true) lets the VSYNC interrupt post exactly one frame
 * start: the falling edge of a VSYNC pulse at least 300 us long. false stops
 * waiting (the interrupt is off outside a wait).
 */
void board_camera_frame_start_to(QActive *ao, QSignal sig);
void board_camera_wait_frame(bool on);

/**
 * Reads the frame whose start was just posted, as board_camera_read() does
 * after its wait (the scheduler is suspended for the frame, 0.39 s).
 * BUS_ERR_BUSY: the frame started too long ago (the AO got the CPU after the
 * first lines), nothing was read; wait for the next one.
 */
bus_status_t board_camera_read_started(uint8_t *frame, size_t len, unsigned scale,
                                       board_cam_frame_info_t *info);

/** LR5: green LED LD2 (PA5), 1 = on. */
const gpio_line_t *board_status_led(void);

/** LR5: milliseconds to kernel ticks, rounded up and at least 1, for QP time
 *  events (QTimeEvt_armX counts ticks of configTICK_RATE_HZ). */
uint32_t board_ms_to_ticks(uint32_t ms);

/** LR5: kernel ticks since the start of the scheduler (the clock of the QP
 *  time events), for periods on a grid of ticks. */
uint32_t board_ticks(void);

/** LR5 step 8: the kernel time as a sys_clock_t (os_clock() of os.h, which
 *  App/ no longer includes): delay_ms() blocks the task instead of spinning. */
const sys_clock_t *board_kernel_clock(void);

/** LR5 step 8: CPU microseconds of the calling task and of the idle task
 *  (kernel run-time stats, os.h), for the STAT and LOAD lines. */
uint64_t board_task_cpu_us(void);
uint64_t board_idle_us(void);

/** LR5 (QSTAT): keep the deepest fill of the queue of ao, a started AO
 *  (the QP port for FreeRTOS does not); false if no more can be watched. */
bool board_ao_queue_watch(QActive const *ao);

/** The most events the queue of ao has held at once since it was watched. */
uint16_t board_ao_queue_max_used(QActive const *ao);

/** LR5: puts the priority of the task that runs on PB1, PB2, PB4 and PB5 (0 is
 *  IDLE), for the logic analyzer. One register write; called from the context
 *  switch of the kernel, so it must stay that short. */
void board_prio_pins(uint32_t priority);

/** Debug marker on PB0 (Arduino A3): toggled by firmware to mark events for the logic analyzer. */
const gpio_line_t *board_debug_marker(void);

/** Write raw bytes to the console UART (USART2 -> ST-LINK VCP, 115200 8N1),
 *  waiting until they are sent. LR5: not for the product, which prints through
 *  the Console AO; only before the Console prints (the start task) and in the
 *  fatal handlers with interrupts off (sends the transmit ring first). */
void board_console_write(const char *buf, size_t len);

/** Console bytes lost since boot: UART overrun, a byte before the kernel runs or
 *  before board_console_lines_to(), a line with no free event or queue entry. */
uint32_t board_console_overflows(void);

/** LR5: longest command line with its NUL (Platform/line_edit.h). */
#define BOARD_CONSOLE_LINE_MAX 32U

/** LR5: a typed command line, posted by the USART2 interrupt. A dynamic event
 *  from the QP pools (Q_NEW_X_FROM_ISR): the receiver lets QP recycle it. */
typedef struct {
    QEvt super;
    uint8_t len;   /* characters in text, without the NUL */
    bool too_long; /* only the start of a longer line: not to be run */
    char text[BOARD_CONSOLE_LINE_MAX];
} board_line_evt_t;

/**
 * LR5: from now on the interrupt edits the received bytes into lines and posts
 * every complete line to ao as a board_line_evt_t with signal sig; bytes before
 * that are lost. Call once, from a task. A line that finds no free event or no
 * room in the queue of ao is lost: its bytes and the line end are added to
 * board_console_overflows().
 */
void board_console_lines_to(QActive *ao, QSignal sig);

/*
 * LR5: transmission without waiting. Bytes go into a ring of
 * BOARD_CONSOLE_TX_SIZE (1024) bytes and the TXE interrupt sends them one by
 * one. One writer only: the Console AO (the fatal path of board_console_write
 * aside).
 */

/** Bytes that board_console_tx_put() takes now. */
size_t board_console_tx_room(void);

/** Copies up to board_console_tx_room() bytes and starts the transmission.
 *  Returns how many were taken; never waits. */
size_t board_console_tx_put(const char *buf, size_t len);

/** True until the ring is empty and its last byte has left the UART. */
bool board_console_tx_busy(void);

/** Sleeps one kernel tick, so the interrupt can make room in the ring. For a
 *  writer that has more to send than fits (long command output). */
void board_console_tx_wait(void);

/** Each time the ring empties and the last byte is sent (TC), posts the static
 *  event sig to ao from the interrupt, without a margin. Call once, from a task. */
void board_console_tx_done_to(QActive *ao, QSignal sig);

/**
 * Change the SPI2 clock divider of the flash bus (APB1 42 MHz / div).
 * div: 2, 4, 8, ..., 256. 4 = 10.5 MHz (default), 32 = 1.3125 MHz (slow enough
 * for the logic analyzer). Anything else -> BUS_ERR_PARAM, bus unchanged.
 * From the owner of the bus only (the Journal), between two transfers.
 */
bus_status_t board_spi_flash_set_clock_div(uint16_t div);

/**
 * User button B1 (PC13, low while pressed). Called from the EXTI interrupt on
 * every edge, with board_micros() of the edge and the level after it
 * (pressed = true: the button is down). Runs in interrupt context: keep it short.
 * The time can be up to 1 ms early while the SysTick interrupt (priority 15)
 * waits behind the button interrupt.
 */
typedef bool (*board_button_fn_t)(void *ctx, uint64_t t_us, bool pressed);

/** Registers the B1 handler and enables its interrupt; fn = NULL disables it.
 *  The handler returns true for an edge that is a press: the interrupt then
 *  posts a board_button_evt_t to the AO of board_button_to(). */
void board_button_on_edge(board_button_fn_t fn, void *ctx);

/** LR5: a press of B1 (QP/C dynamic event from the QP pools): the time of its
 *  edge. The receiver measures the reaction from t_us. */
typedef struct {
    QEvt super;
    uint64_t t_us;
} board_button_evt_t;

/** The AO and the signal of the press events. Call once, from a task, before
 *  board_button_on_edge(). A press with no free event or no room in the queue is
 *  counted in board_button_lost(). */
void board_button_to(QActive *ao, QSignal sig);

/** Presses that could not be posted since boot. */
uint32_t board_button_lost(void);

/** RAM use for the mem console command, in bytes. */
typedef struct {
    uint32_t static_bytes;   /* .data + .bss                                     */
    uint32_t heap_bytes;     /* heap handed out by _sbrk so far                  */
    uint32_t stack_reserved; /* _Min_Stack_Size of the linker script             */
    uint32_t stack_used;     /* deepest stack since boot (painted by board_init) */
    uint32_t stack_free;     /* painted RAM never touched: room left for stack   */
} board_mem_t;

/** RAM use now. stack_used and stack_free are 0 if the RAM was not painted. */
void board_mem_read(board_mem_t *m);

/**
 * Prints "RTOS,OK,kernel=..,tick_hz=..,heap=.." and starts the scheduler
 * (QF_run). LR5: no start task any more, the AOs run the start-up. Never
 * returns. Only main.c calls it; App/ does not see the kernel.
 */
void board_start_os(void);

#ifdef __cplusplus
}
#endif

#endif /* PLATFORM_BOARD_H */
