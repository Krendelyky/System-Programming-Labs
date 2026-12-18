/**
 * @file    cam_capture.c
 * @brief   OV7670 frame capture by polling GPIO (the STM32F411 has no DCMI).
 *
 * The camera stays in its reset format: VGA 640x480, YUV422 in U Y V Y order,
 * data valid on the rising edge of PCLK while HREF is high. Every luma byte of
 * every line is added into a column accumulator; each scale x scale block of
 * pixels becomes one output pixel (box filter). scale 4 -> 160x120, scale 2 ->
 * 320x240. Averaging instead of skipping pixels lowers the sensor noise and
 * removes the aliasing of plain decimation.
 *
 * The CPU is busy for the whole frame: it follows every PCLK edge of every
 * line. Interrupts are masked from the wait for HREF to the end of each line,
 * otherwise a SysTick or UART interrupt longer than half a PCLK period drops a
 * byte and shifts the rest of the line; pending interrupts run in the
 * horizontal blanking gap between lines. The polling loop keeps up with PCLK
 * only up to 2 MHz, so the camera must run with CLKRC >= BOARD_CAM_CLKRC.
 *
 * LR4: masking interrupts per line is not enough under FreeRTOS. A task woken
 * in the gap after a line (imu runs 0.94 ms, longer than the gap) returns to the
 * capture in the middle of a later line, and every frame comes out short
 * (bytes_min about 830 of 1280 on the stand). With CAM_FRAME_LOCK=1 (default)
 * the scheduler is suspended from the start of the frame to its end: interrupts
 * still run between lines, but no task switch happens for 0.39 s. The wait for
 * VSYNC (up to 0.4 s) stays preemptible. CAM_FRAME_LOCK=0 keeps the frame
 * preemptible, for the comparison in docs/rtos-design.md.
 *
 * LR5: the Camera AO does not wait for VSYNC at all. The VSYNC interrupt (both
 * edges of PC8) posts the frame start, and the AO reads the lines that follow
 * (board_camera_read_started). The vertical back porch, from the end of VSYNC
 * to the first line, is 17 lines (13 ms at 2 MHz PCLK): an AO that gets the CPU
 * later has missed lines and waits for the next frame instead.
 */
#pragma GCC optimize("O2") /* the PCLK polling loop: -Og loses bytes above 1.33 MHz */
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "board.h"
#include "board_config.h"
#include "qpc.h"

#ifndef CAM_FRAME_LOCK
#define CAM_FRAME_LOCK 1
#endif

#define CAM_W      640u
#define CAM_LINES  480u
#define LINE_BYTES (2u * CAM_W) /* YUV422: 2 bytes per pixel  */
#define Y_PHASE    1u           /* U Y V Y: luma on odd bytes */

/* VSYNC is high for 3 line periods (>= 0.6 ms even at full speed). Only a pulse
 * that stays high this long starts a frame; shorter ones are counted as glitches.
 * Inside the frame VSYNC is not trusted at all: the frame ends after 480 HREF lines. */
#define VSYNC_MIN_US 300u

/* Longest delay from the frame start to the read: well inside the 13 ms of
 * the vertical back porch. */
#define FRAME_LATE_US 8000u

/* A frame lasts 0.1 s * (CLKRC + 1): 0.4 s at BOARD_CAM_CLKRC. One second covers
 * a whole frame period plus the pulse, and bounds the stall of the main loop
 * when the camera is gone. */
#define FRAME_WAIT_MS 1000u

#define VSYNC_HIGH() ((BOARD_CAM_VSYNC_PORT->IDR & BOARD_CAM_VSYNC_PIN) != 0u)
#define HREF_HIGH()  ((BOARD_CAM_HREF_PORT->IDR & BOARD_CAM_HREF_PIN) != 0u)
#define PCLK_HIGH()  ((BOARD_CAM_PCLK_PORT->IDR & BOARD_CAM_PCLK_PIN) != 0u)

static uint16_t acc[CAM_W / 2u]; /* column sums for the widest output (320) */

static uint32_t cycles_per_ms(void)
{
    return SystemCoreClock / 1000u;
}

/* Spin until cond is true; false after timeout_ms (DWT cycle counter). */
#define WAIT_FOR(cond, timeout_ms)                                                                 \
    __extension__({                                                                                \
        const uint32_t t0_ = DWT->CYCCNT;                                                          \
        const uint32_t lim_ = (timeout_ms) * cycles_per_ms();                                      \
        int ok_ = 1;                                                                               \
        while (!(cond)) {                                                                          \
            if (DWT->CYCCNT - t0_ > lim_) {                                                        \
                ok_ = 0;                                                                           \
                break;                                                                             \
            }                                                                                      \
        }                                                                                          \
        ok_;                                                                                       \
    })

/* Stops task switching for the frame, if the scheduler runs at all (the
 * self-test at boot captures before it starts). */
static bool frame_lock(void)
{
    if (CAM_FRAME_LOCK == 0 || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
        return false;
    }
    vTaskSuspendAll();
    return true;
}

static void frame_unlock(bool locked)
{
    if (locked) {
        (void)xTaskResumeAll();
    }
}

static int vsync_pulse(uint16_t *glitches)
{
    const uint32_t t0 = DWT->CYCCNT;
    const uint32_t lim = VSYNC_MIN_US * (SystemCoreClock / 1000000u);
    while (DWT->CYCCNT - t0 < lim) {
        if (!VSYNC_HIGH()) {
            (*glitches)++;
            return 0;
        }
    }
    return 1;
}

/* The 480 lines of a frame that has just started (VSYNC fell at t_wait or
 * was waited for since t_wait), averaged into frame. */
static bus_status_t read_lines(uint8_t *frame, unsigned scale, unsigned out_w, unsigned out_h,
                               board_cam_frame_info_t *info, uint32_t t_wait)
{
    const bool locked = frame_lock();
    const uint32_t t_start = DWT->CYCCNT;
    info->wait_us = (t_start - t_wait) / (SystemCoreClock / 1000000u);
    const unsigned col_shift = (scale == 2u) ? 2u : 3u;
    const unsigned avg_shift = (scale == 2u) ? 2u : 4u; /* / (scale * scale) */
    info->bytes_min = 0xFFFFu;
    memset(acc, 0, sizeof acc);
    unsigned row = 0;

    for (unsigned line = 0; line < CAM_LINES; line++) {
        /* Mask interrupts before HREF rises: an ISR entered at the first PCLK edge
         * would drop the first bytes. Pending ISRs run in the gap after each line. */
        __disable_irq();
        if (!WAIT_FOR(HREF_HIGH(), 200u)) {
            __enable_irq();
            break;
        }
        if (VSYNC_HIGH()) {
            info->vsync_glitches++; /* VSYNC must be low while lines are clocked out */
        }
        uint32_t n = 0;
        while (HREF_HIGH()) {
            while (!PCLK_HIGH()) {
                if (!HREF_HIGH()) {
                    goto line_done;
                }
            }
            const uint32_t d = BOARD_CAM_DATA_PORT->IDR & BOARD_CAM_DATA_MASK;
            if ((n & 1u) == Y_PHASE && n < LINE_BYTES) {
                acc[n >> col_shift] += (uint16_t)d;
            }
            n++;
            while (PCLK_HIGH()) {
                if (!HREF_HIGH()) {
                    goto line_done;
                }
            }
        }
    line_done:
        __enable_irq();

        info->lines++;
        if (n < info->bytes_min) {
            info->bytes_min = (uint16_t)n;
        }
        if (n > info->bytes_max) {
            info->bytes_max = (uint16_t)n;
        }

        /* Last line of a block: write the averaged row (in the blanking gap). */
        if ((line % scale) == scale - 1u && row < out_h) {
            uint8_t *dst = &frame[row * out_w];
            for (unsigned c = 0; c < out_w; c++) {
                dst[c] = (uint8_t)(acc[c] >> avg_shift);
                acc[c] = 0;
            }
            row++;
        }
    }
    info->frame_us = (DWT->CYCCNT - t_start) / (SystemCoreClock / 1000000u);
    frame_unlock(locked);
    if (info->lines == 0u) {
        info->bytes_min = 0;
        return BUS_ERR_TIMEOUT;
    }
    if (row != out_h || info->lines != CAM_LINES) {
        return BUS_ERR_DATA;
    }
    /* Every line must deliver all 1280 bytes, otherwise PCLK edges were missed. */
    return (info->bytes_min == LINE_BYTES && info->bytes_max == LINE_BYTES) ? BUS_OK
                                                                            : BUS_ERR_DATA;
}


bus_status_t board_camera_read(uint8_t *frame, size_t len, unsigned scale,
                               board_cam_frame_info_t *info)
{
    board_cam_frame_info_t local;
    if (info == NULL) {
        info = &local;
    }
    memset(info, 0, sizeof *info);
    if (frame == NULL || (scale != 2u && scale != 4u)) {
        return BUS_ERR_PARAM;
    }
    const unsigned out_w = CAM_W / scale;
    const unsigned out_h = CAM_LINES / scale;
    if (len < (size_t)out_w * out_h) {
        return BUS_ERR_PARAM;
    }
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* Frame start = falling edge of a real VSYNC pulse. */
    const uint32_t t_wait = DWT->CYCCNT;
    for (;;) {
        if (DWT->CYCCNT - t_wait > FRAME_WAIT_MS * cycles_per_ms()) {
            info->bytes_min = 0;
            return BUS_ERR_TIMEOUT;
        }
        if (WAIT_FOR(VSYNC_HIGH(), 100u) && vsync_pulse(&info->vsync_glitches)) {
            break;
        }
    }
    if (!WAIT_FOR(!VSYNC_HIGH(), 100u)) {
        info->bytes_min = 0;
        return BUS_ERR_TIMEOUT;
    }
    return read_lines(frame, scale, out_w, out_h, info, t_wait);
}

bus_status_t board_camera_capture(uint8_t *frame, size_t len)
{
    return board_camera_read(frame, len, 4u, NULL);
}

/* ------------------------------------------------ LR5: frame start event */
static QActive *volatile start_ao;
static QEvt start_evt; /* static event: QP never frees it */
static volatile bool waiting;
static volatile uint32_t rise_cycles; /* DWT at the rising edge of VSYNC */
static volatile uint32_t fall_cycles; /* DWT at the posted frame start  */
static volatile uint16_t start_glitches;

void board_camera_frame_start_to(QActive *ao, QSignal sig)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    HAL_NVIC_DisableIRQ(BOARD_CAM_VSYNC_IRQn);
    __HAL_RCC_GPIOC_CLK_ENABLE();
    GPIO_InitTypeDef pin = {
        .Pin = BOARD_CAM_VSYNC_PIN,
        .Mode = GPIO_MODE_IT_RISING_FALLING, /* also routes EXTI8 to port C */
        .Pull = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    HAL_GPIO_Init(BOARD_CAM_VSYNC_PORT, &pin);
    HAL_NVIC_SetPriority(BOARD_CAM_VSYNC_IRQn, BOARD_CAM_VSYNC_IRQ_PRIORITY, 0);
    static const QEvt proto = QEVT_INITIALIZER(0U);
    start_evt = proto;
    start_evt.sig = sig;
    start_ao = ao;
}

void board_camera_wait_frame(bool on)
{
    HAL_NVIC_DisableIRQ(BOARD_CAM_VSYNC_IRQn);
    waiting = on;
    if (on) {
        rise_cycles = 0u;
        __HAL_GPIO_EXTI_CLEAR_IT(BOARD_CAM_VSYNC_PIN); /* no edge from before */
        HAL_NVIC_EnableIRQ(BOARD_CAM_VSYNC_IRQn);
    }
}

void BOARD_CAM_VSYNC_IRQHandler(void)
{
    if (__HAL_GPIO_EXTI_GET_IT(BOARD_CAM_VSYNC_PIN) == 0U) {
        return;
    }
    __HAL_GPIO_EXTI_CLEAR_IT(BOARD_CAM_VSYNC_PIN);
    const uint32_t now = DWT->CYCCNT;
    if (VSYNC_HIGH()) {
        rise_cycles = now;
        return;
    }
    const uint32_t high_us = (now - rise_cycles) / (SystemCoreClock / 1000000u);
    if (!waiting || rise_cycles == 0u) {
        return;
    }
    if (high_us < VSYNC_MIN_US) {
        start_glitches++;
        return;
    }
    waiting = false;
    HAL_NVIC_DisableIRQ(BOARD_CAM_VSYNC_IRQn);
    fall_cycles = now;
    BaseType_t woken = pdFALSE;
    QACTIVE_POST_FROM_ISR(start_ao, &start_evt, &woken, NULL);
    portYIELD_FROM_ISR(woken);
}

bus_status_t board_camera_read_started(uint8_t *frame, size_t len, unsigned scale,
                                       board_cam_frame_info_t *info)
{
    board_cam_frame_info_t local;
    if (info == NULL) {
        info = &local;
    }
    memset(info, 0, sizeof *info);
    if (frame == NULL || (scale != 2u && scale != 4u)) {
        return BUS_ERR_PARAM;
    }
    const unsigned out_w = CAM_W / scale;
    const unsigned out_h = CAM_LINES / scale;
    if (len < (size_t)out_w * out_h) {
        return BUS_ERR_PARAM;
    }
    const uint32_t t_fall = fall_cycles;
    if ((DWT->CYCCNT - t_fall) / (SystemCoreClock / 1000000u) > FRAME_LATE_US || HREF_HIGH()) {
        return BUS_ERR_BUSY;
    }
    info->vsync_glitches = start_glitches;
    start_glitches = 0u;
    return read_lines(frame, scale, out_w, out_h, info, t_fall);
}
