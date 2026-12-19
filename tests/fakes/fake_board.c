#include "fake_board.h"

#include <string.h>

#include "fake_os.h"
#include "unity.h"

fake_i2c_t fake_board_i2c;
fake_spi_t fake_board_spi;
fake_clock_t fake_board_clock;
fake_gpio_t fake_board_cam_reset, fake_board_cam_pwdn, fake_board_marker;
fake_gpio_t fake_board_led;
char fake_board_console[FAKE_BOARD_CONSOLE];
size_t fake_board_console_len;
unsigned fake_board_init_calls;
uint16_t fake_board_spi_div;
uint64_t fake_board_extra_us;
const spi_dev_t *fake_board_flash;
uint32_t fake_board_overflows;
unsigned fake_board_i2c_resets;
uint32_t fake_board_cycles;
bus_status_t fake_board_camera_status;
uint8_t fake_board_camera_fill;
unsigned fake_board_captures;
board_mem_t fake_board_mem;
bool fake_board_tx_hold;
size_t fake_board_tx_pending;
QActive *fake_board_tx_done_ao, *fake_board_lines_ao;
QSignal fake_board_tx_done_sig, fake_board_lines_sig;
unsigned fake_board_tx_waits;

static board_button_fn_t button_fn;
static void *button_ctx;
static QActive *button_ao;
static QSignal button_sig;
uint32_t fake_board_button_lost;

static void gpio_write(void *ctx, int level)
{
    fake_gpio_t *fake = ctx;
    TEST_ASSERT_TRUE_MESSAGE(fake->writes < FAKE_GPIO_LOG, "GPIO log overflow");
    fake->log[fake->writes] = level;
    fake->log_ms[fake->writes] = fake->clock != NULL ? fake->clock->now_ms : 0U;
    fake->writes++;
    fake->level = level;
}

static int gpio_read(void *ctx)
{
    return ((fake_gpio_t *)ctx)->level;
}

void fake_gpio_init(fake_gpio_t *fake, int level, const fake_clock_t *clock)
{
    memset(fake, 0, sizeof *fake);
    fake->line = (gpio_line_t){ .write = gpio_write, .read = gpio_read, .ctx = fake };
    fake->level = level;
    fake->clock = clock;
}

void fake_board_reset(void)
{
    fake_board_frame_ao = NULL;
    fake_board_frame_waiting = false;
    fake_board_frame_status = BUS_OK;
    fake_i2c_init(&fake_board_i2c);
    fake_spi_init(&fake_board_spi);
    fake_clock_init(&fake_board_clock);
    /* Reset levels of firmware.ioc: RESET high (released), PWDN low, marker low. */
    fake_gpio_init(&fake_board_cam_reset, 1, &fake_board_clock);
    fake_gpio_init(&fake_board_cam_pwdn, 0, &fake_board_clock);
    fake_gpio_init(&fake_board_marker, 0, &fake_board_clock);
    fake_gpio_init(&fake_board_led, 0, &fake_board_clock);
    fake_board_console[0] = '\0';
    fake_board_console_len = 0;
    fake_board_init_calls = 0;
    fake_board_spi_div = 4;
    fake_board_extra_us = 0;
    fake_board_flash = NULL;
    fake_board_overflows = 0;
    fake_board_i2c_resets = 0;
    fake_board_cycles = 0;
    fake_board_camera_status = BUS_OK;
    fake_board_camera_fill = 0x80;
    fake_board_captures = 0;
    memset(&fake_board_mem, 0, sizeof fake_board_mem);
    button_fn = NULL;
    button_ctx = NULL;
    button_ao = NULL;
    fake_board_button_lost = 0;
    fake_os_reset();
    fake_board_tx_hold = false;
    fake_board_tx_pending = 0;
    fake_board_tx_done_ao = NULL;
    fake_board_lines_ao = NULL;
    fake_board_tx_done_sig = 0;
    fake_board_lines_sig = 0;
    fake_board_tx_waits = 0;
}

void board_button_on_edge(board_button_fn_t fn, void *ctx)
{
    button_fn = fn;
    button_ctx = ctx;
}

void board_button_to(QActive *ao, QSignal sig)
{
    button_ao = ao;
    button_sig = sig;
}

uint32_t board_button_lost(void)
{
    return fake_board_button_lost;
}

/* As the EXTI handler of Platform/board.c: an accepted press becomes an event. */
void fake_board_button(uint64_t t_us, bool pressed)
{
    if (button_fn == NULL || !button_fn(button_ctx, t_us, pressed)) {
        return;
    }
    board_button_evt_t *e = Q_NEW_X(board_button_evt_t, 0U, (enum_t)button_sig);
    if (e == NULL || button_ao == NULL) {
        fake_board_button_lost++;
        return;
    }
    e->t_us = t_us;
    if (!QACTIVE_POST_X(button_ao, &e->super, 0U, (void *)0)) {
        fake_board_button_lost++;
    }
}

bool fake_board_button_enabled(void)
{
    return button_fn != NULL;
}

void board_mem_read(board_mem_t *m)
{
    *m = fake_board_mem;
}

uint32_t board_console_overflows(void)
{
    return fake_board_overflows;
}

bus_status_t board_spi_flash_set_clock_div(uint16_t div)
{
    if (div < 2U || div > 256U || (div & (div - 1U)) != 0U) {
        return BUS_ERR_PARAM;
    }
    fake_board_spi_div = div;
    return BUS_OK;
}

void board_init(void)
{
    fake_board_init_calls++;
}

const i2c_bus_t *board_i2c_sensors(void)
{
    return &fake_board_i2c.bus;
}

bus_status_t board_i2c_sensors_reset(void)
{
    fake_board_i2c_resets++;
    return BUS_OK;
}

const spi_dev_t *board_spi_flash(void)
{
    return fake_board_flash != NULL ? fake_board_flash : &fake_board_spi.dev;
}

const sys_clock_t *board_clock(void)
{
    return &fake_board_clock.clock;
}

uint32_t board_cycles(void)
{
    return fake_board_cycles;
}

uint32_t board_cycles_per_us(void)
{
    return 84U;
}

uint64_t board_micros(void)
{
    return (uint64_t)fake_board_clock.now_ms * 1000U + fake_board_extra_us;
}

bus_status_t board_camera_capture(uint8_t *frame, size_t len)
{
    fake_board_captures++;
    if (fake_board_camera_status == BUS_OK) {
        memset(frame, fake_board_camera_fill, len);
    }
    return fake_board_camera_status;
}

bus_status_t board_camera_read(uint8_t *frame, size_t len, unsigned scale,
                               board_cam_frame_info_t *info)
{
    board_cam_frame_info_t local;
    if (info == NULL) {
        info = &local;
    }
    memset(info, 0, sizeof *info);
    const size_t need = (size_t)(640U / scale) * (480U / scale);
    if (frame == NULL || (scale != 2U && scale != 4U) || len < need) {
        return BUS_ERR_PARAM;
    }
    fake_board_captures++;
    if (fake_board_camera_status == BUS_OK) {
        memset(frame, fake_board_camera_fill, need);
        *info = (board_cam_frame_info_t){ .wait_us = 120000, .frame_us = 389600, .lines = 480,
                                          .bytes_min = 1280, .bytes_max = 1280 };
    }
    return fake_board_camera_status;
}

/* LR5: the frame start of the VSYNC interrupt, raised by the tests. */
QActive *fake_board_frame_ao;
QSignal fake_board_frame_sig;
bool fake_board_frame_waiting;
bus_status_t fake_board_frame_status; /* of the next board_camera_read_started() */

void board_camera_frame_start_to(QActive *ao, QSignal sig)
{
    fake_board_frame_ao = ao;
    fake_board_frame_sig = sig;
}

void board_camera_wait_frame(bool on)
{
    fake_board_frame_waiting = on;
}

bool fake_board_frame_start(void)
{
    static QEvt start;
    static const QEvt proto = QEVT_INITIALIZER(0U);
    if (!fake_board_frame_waiting || fake_board_frame_ao == NULL) {
        return false;
    }
    fake_board_frame_waiting = false;
    start = proto;
    start.sig = fake_board_frame_sig;
    QACTIVE_POST(fake_board_frame_ao, &start, (void *)0);
    return true;
}

bus_status_t board_camera_read_started(uint8_t *frame, size_t len, unsigned scale,
                                       board_cam_frame_info_t *info)
{
    const bus_status_t forced = fake_board_frame_status;
    fake_board_frame_status = BUS_OK;
    if (forced == BUS_ERR_BUSY) {
        return BUS_ERR_BUSY;
    }
    return board_camera_read(frame, len, scale, info);
}

const gpio_line_t *board_cam_reset(void)
{
    return &fake_board_cam_reset.line;
}

const gpio_line_t *board_cam_pwdn(void)
{
    return &fake_board_cam_pwdn.line;
}

const gpio_line_t *board_debug_marker(void)
{
    return &fake_board_marker.line;
}

const gpio_line_t *board_status_led(void)
{
    return &fake_board_led.line;
}

/* The board ticks at 1000 Hz (FreeRTOSConfig.h): one tick per millisecond. */
uint32_t board_ticks(void)
{
    return fake_board_clock.now_ms;
}

/* LR5 step 8: the kernel parts of board.h are those of the fake OS. */
const sys_clock_t *board_kernel_clock(void)
{
    return os_clock();
}

uint64_t board_task_cpu_us(void)
{
    return os_task_cpu_us();
}

uint64_t board_idle_us(void)
{
    return os_idle_us();
}

/* On the host the AO queue is a QEQueue, which keeps its minimum itself:
 * end + 1 entries with the front one. */
bool board_ao_queue_watch(QActive const *ao)
{
    (void)ao;
    return true;
}

uint16_t board_ao_queue_max_used(QActive const *ao)
{
    return (uint16_t)((ao->eQueue.end + 1U) - ao->eQueue.nMin);
}

uint32_t board_ms_to_ticks(uint32_t ms)
{
    return ms == 0U ? 1U : ms;
}

void board_console_write(const char *buf, size_t len)
{
    TEST_ASSERT_TRUE_MESSAGE(fake_board_console_len + len < FAKE_BOARD_CONSOLE,
                             "console buffer overflow");
    memcpy(&fake_board_console[fake_board_console_len], buf, len);
    fake_board_console_len += len;
    fake_board_console[fake_board_console_len] = '\0';
}

/* LR5 transmit ring. By default the UART is infinitely fast: every byte is
 * sent at once and the ring is never busy. With fake_board_tx_hold the bytes
 * stay pending (busy, less room) until fake_board_tx_drain(). The text goes to
 * fake_board_console either way. */
size_t board_console_tx_room(void)
{
    return FAKE_BOARD_TX_SIZE - fake_board_tx_pending;
}

size_t board_console_tx_put(const char *buf, size_t len)
{
    const size_t room = board_console_tx_room();
    if (len > room) {
        len = room;
    }
    board_console_write(buf, len);
    if (fake_board_tx_hold) {
        fake_board_tx_pending += len;
    }
    return len;
}

bool board_console_tx_busy(void)
{
    return fake_board_tx_pending != 0U;
}

/* A writer waits a tick: the fake UART sends everything meanwhile. */
void board_console_tx_wait(void)
{
    fake_board_tx_waits++;
    fake_board_tx_pending = 0;
}

void board_console_tx_done_to(QActive *ao, QSignal sig)
{
    fake_board_tx_done_ao = ao;
    fake_board_tx_done_sig = sig;
}

void board_console_lines_to(QActive *ao, QSignal sig)
{
    fake_board_lines_ao = ao;
    fake_board_lines_sig = sig;
}

void fake_board_tx_drain(void)
{
    fake_board_tx_pending = 0;
}
