/*
 * board.h implemented for the LR2 stand. Every pin and handle comes from
 * board_config.h; this file only wires them to the bus contract objects.
 */
#include "board.h"

#include "FreeRTOS.h"
#include "stream_buffer.h"
#include "task.h"
#include "board_config.h"
#include "bus_hal.h"
#include "bus_lock.h"
#include "line_edit.h"
#include "mem_scan.h"
#include "os.h"

#include <string.h>

/* An interrupt that calls ...FromISR() must not be above the kernel's limit
 * (numerically smaller), or the port's configASSERT stops the firmware. */
_Static_assert(BOARD_CONSOLE_IRQ_PRIORITY >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY,
               "console IRQ priority above configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY");
_Static_assert(BOARD_BUTTON_IRQ_PRIORITY >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY,
               "button IRQ priority above configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY");
_Static_assert(TICK_INT_PRIORITY <= configLIBRARY_LOWEST_INTERRUPT_PRIORITY,
               "HAL tick priority out of range");

static bus_hal_i2c_t i2c_sensors_ctx = {
    .hi2c = BOARD_I2C_SENSORS,
    .timeout_ms = BOARD_I2C_TIMEOUT_MS,
};

static bus_hal_spi_t spi_flash_ctx = {
    .hspi = BOARD_SPI_FLASH,
    .cs_port = BOARD_FLASH_CS_PORT,
    .cs_pin = BOARD_FLASH_CS_PIN,
    .timeout_ms = BOARD_SPI_TIMEOUT_MS,
};

static bus_hal_gpio_t cam_reset_ctx = { BOARD_CAM_RESET_PORT, BOARD_CAM_RESET_PIN };
static bus_hal_gpio_t cam_pwdn_ctx = { BOARD_CAM_PWDN_PORT, BOARD_CAM_PWDN_PIN };
static bus_hal_gpio_t dbg_marker_ctx = { BOARD_DBG_MARKER_PORT, BOARD_DBG_MARKER_PIN };

/*
 * LR4: console bytes go from the interrupt into a kernel stream buffer (one
 * writer, the interrupt; one reader, the console task), so the reader can sleep
 * until a byte comes instead of polling. Same size as the LR3 ring, so rx_lost
 * stays comparable (hypothesis of O-3). Bytes before the scheduler starts are
 * counted as lost: a ...FromISR() call is not allowed then.
 */
static StreamBufferHandle_t rx_stream;
static volatile uint32_t rx_lost; /* buffer full, hardware overrun or no kernel yet */
static int rx_peeked = -1;        /* byte taken by board_console_wait(), reader only */

/*
 * LR5: once an AO takes the lines (board_console_lines_to), the interrupt edits
 * the bytes itself and posts each complete line as one event, so the AO never
 * waits for a byte. A line may take the last free event (the prints leave
 * two for it); it leaves two queue entries for TX_DONE, which has no margin.
 */
#define LINE_POOL_MARGIN  0U
#define LINE_QUEUE_MARGIN 2U

_Static_assert(BOARD_CONSOLE_LINE_MAX == LINE_EDIT_MAX, "line event and line editor differ");

static line_edit_t rx_line;      /* the interrupt only */
static QActive *volatile line_ao; /* NULL: bytes go to rx_stream (LR4) */
static QSignal line_sig;

static void rx_line_byte(uint8_t byte, BaseType_t *woken)
{
    if (!line_edit_put(&rx_line, byte)) {
        return;
    }
    const uint32_t bytes = (uint32_t)rx_line.len + 1U; /* with the line end */
    board_line_evt_t *e;
    Q_NEW_X_FROM_ISR(e, board_line_evt_t, LINE_POOL_MARGIN, (enum_t)line_sig);
    if (e == NULL) {
        rx_lost += bytes;
    } else {
        e->len = rx_line.len;
        e->too_long = line_edit_too_long(&rx_line);
        memcpy(e->text, rx_line.text, (size_t)rx_line.len + 1U);
        /* On failure the port recycles the event itself. */
        QActive *const ao = line_ao;
        if (!QACTIVE_POST_X_FROM_ISR(ao, &e->super, LINE_QUEUE_MARGIN, woken, NULL)) {
            rx_lost += bytes;
        }
    }
    line_edit_clear(&rx_line);
}

/*
 * LR5: transmission without waiting. The writer (the Console AO) copies bytes
 * into a ring and enables TXE; the interrupt puts one byte into DR per TXE.
 * When the ring is empty it waits for TC (the last byte has left the shift
 * register) and posts the static TX_DONE event. One writer, one reader: the
 * writer moves only tx_head, the interrupt only tx_tail.
 */
#define TX_MASK (BOARD_CONSOLE_TX_SIZE - 1U)
_Static_assert((BOARD_CONSOLE_TX_SIZE & TX_MASK) == 0U, "TX size must be a power of two");

static char tx_buf[BOARD_CONSOLE_TX_SIZE];
static volatile uint32_t tx_head;   /* bytes ever written; the writer only */
static volatile uint32_t tx_tail;   /* bytes ever sent to DR; the interrupt only */
static volatile bool tx_active;     /* TXE or TC interrupt enabled */
static QActive *volatile tx_done_ao; /* NULL: nobody is told */
static QEvt tx_done_evt = QEVT_INITIALIZER(0);

static void console_rx(USART_TypeDef *uart, uint32_t sr, BaseType_t *woken)
{
    if ((sr & (USART_SR_RXNE | USART_SR_ORE)) == 0U) {
        return;
    }
    const uint8_t byte = (uint8_t)uart->DR; /* reading DR clears RXNE and ORE */
    if ((sr & USART_SR_ORE) != 0U) {
        rx_lost++;
    }
    if ((sr & USART_SR_RXNE) == 0U) {
        return;
    }
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED) {
        rx_lost++; /* no ...FromISR() call before the kernel runs */
    } else if (line_ao != NULL) {
        rx_line_byte(byte, woken);
    } else if (rx_stream == NULL || xStreamBufferSendFromISR(rx_stream, &byte, 1, woken) != 1U) {
        rx_lost++;
    }
}

static void console_tx(USART_TypeDef *uart, uint32_t sr, BaseType_t *woken)
{
    const uint32_t cr1 = uart->CR1;
    if ((cr1 & USART_CR1_TXEIE) != 0U && (sr & USART_SR_TXE) != 0U) {
        if (tx_tail != tx_head) {
            uart->DR = (uint8_t)tx_buf[tx_tail & TX_MASK];
            tx_tail = tx_tail + 1U;
        } else {
            CLEAR_BIT(uart->CR1, USART_CR1_TXEIE);
            SET_BIT(uart->CR1, USART_CR1_TCIE);
        }
    }
    if ((cr1 & USART_CR1_TCIE) != 0U && (sr & USART_SR_TC) != 0U) {
        CLEAR_BIT(uart->CR1, USART_CR1_TCIE);
        if (tx_tail != tx_head) {
            SET_BIT(uart->CR1, USART_CR1_TXEIE); /* written meanwhile */
            return;
        }
        tx_active = false;
        QActive *const ao = tx_done_ao;
        if (ao != NULL && xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
            /* Static event, no margin: the receiver keeps room for it. */
            QACTIVE_POST_FROM_ISR(ao, &tx_done_evt, woken, NULL);
        }
    }
}

void BOARD_CONSOLE_IRQHandler(void)
{
    USART_TypeDef *uart = BOARD_CONSOLE_UART->Instance;
    const uint32_t sr = uart->SR;
    BaseType_t woken = pdFALSE;
    console_rx(uart, sr, &woken);
    console_tx(uart, sr, &woken);
    portYIELD_FROM_ISR(woken);
}

size_t board_console_tx_room(void)
{
    return BOARD_CONSOLE_TX_SIZE - (size_t)(tx_head - tx_tail);
}

size_t board_console_tx_put(const char *buf, size_t len)
{
    const size_t room = board_console_tx_room();
    if (len > room) {
        len = room;
    }
    if (len == 0U) {
        return 0U;
    }
    const uint32_t head = tx_head;
    for (size_t i = 0; i < len; i++) {
        tx_buf[(head + (uint32_t)i) & TX_MASK] = buf[i];
    }
    __DMB(); /* the bytes before the new head */
    tx_head = head + (uint32_t)len;
    /* CR1 is also changed by the interrupt: no read-modify-write race. */
    taskENTER_CRITICAL();
    tx_active = true;
    SET_BIT(BOARD_CONSOLE_UART->Instance->CR1, USART_CR1_TXEIE);
    taskEXIT_CRITICAL();
    return len;
}

bool board_console_tx_busy(void)
{
    return tx_active;
}

void board_console_tx_wait(void)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        vTaskDelay(1); /* about 11 bytes at 115200 baud */
    }
}

void board_console_tx_done_to(QActive *ao, QSignal sig)
{
    taskENTER_CRITICAL();
    tx_done_evt.sig = sig;
    tx_done_ao = ao;
    taskEXIT_CRITICAL();
}

/* Fatal path, interrupts off: what is still in the ring goes out by polling
 * first, so the lines before a FATAL line are not lost. */
static void tx_drain_polling(void)
{
    USART_TypeDef *uart = BOARD_CONSOLE_UART->Instance;
    CLEAR_BIT(uart->CR1, USART_CR1_TXEIE | USART_CR1_TCIE);
    while (tx_tail != tx_head) {
        while ((uart->SR & USART_SR_TXE) == 0U) {
        }
        uart->DR = (uint8_t)tx_buf[tx_tail & TX_MASK];
        tx_tail = tx_tail + 1U;
    }
    tx_active = false;
}

void board_console_lines_to(QActive *ao, QSignal sig)
{
    taskENTER_CRITICAL();
    line_edit_clear(&rx_line);
    line_sig = sig;
    line_ao = ao;
    taskEXIT_CRITICAL();
}

/* B1: the handler App/ registered; read by the interrupt only. */
static board_button_fn_t button_fn;
static void *button_ctx;

void BOARD_BUTTON_IRQHandler(void)
{
    if (__HAL_GPIO_EXTI_GET_IT(BOARD_BUTTON_PIN) == 0U) {
        return;
    }
    __HAL_GPIO_EXTI_CLEAR_IT(BOARD_BUTTON_PIN);
    const uint64_t t_us = board_micros();
    const bool pressed = HAL_GPIO_ReadPin(BOARD_BUTTON_PORT, BOARD_BUTTON_PIN) == GPIO_PIN_RESET;
    if (button_fn != NULL) {
        button_fn(button_ctx, t_us, pressed);
    }
}

static void button_init(void)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    GPIO_InitTypeDef pin = {
        .Pin = BOARD_BUTTON_PIN,
        .Mode = GPIO_MODE_IT_RISING_FALLING, /* also enables SYSCFG and routes EXTI13 */
        .Pull = GPIO_NOPULL,                 /* the board has its own pull-up */
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    HAL_GPIO_Init(BOARD_BUTTON_PORT, &pin);
    HAL_NVIC_SetPriority(BOARD_BUTTON_IRQn, BOARD_BUTTON_IRQ_PRIORITY, 0);
}

void board_button_on_edge(board_button_fn_t fn, void *ctx)
{
    HAL_NVIC_DisableIRQ(BOARD_BUTTON_IRQn);
    button_fn = fn;
    button_ctx = ctx;
    if (fn != NULL) {
        __HAL_GPIO_EXTI_CLEAR_IT(BOARD_BUTTON_PIN); /* no press from before */
        HAL_NVIC_EnableIRQ(BOARD_BUTTON_IRQn);
    }
}

/* ------------------------------------------------------------ RAM use */
/* Linker script symbols: only their addresses mean something. */
extern uint32_t _sdata, _ebss, _end, _estack, _Min_Stack_Size;
void *_sbrk(ptrdiff_t incr); /* Core/Src/sysmem.c */

static uintptr_t painted_lo, painted_hi; /* 0: nothing painted */

static uintptr_t align4(uintptr_t a)
{
    return (a + 3U) & ~(uintptr_t)3U;
}

/* Everything between the heap end and the stack pointer is still unused at boot. */
static void stack_paint(void)
{
    const uintptr_t lo = align4((uintptr_t)_sbrk(0));
    const uintptr_t hi = (__get_MSP() - BOARD_STACK_PAINT_GUARD) & ~(uintptr_t)3U;
    if (hi <= lo) {
        return;
    }
    mem_paint((uint32_t *)lo, (hi - lo) / 4U, BOARD_STACK_PAINT);
    painted_lo = lo;
    painted_hi = hi;
}

void board_mem_read(board_mem_t *m)
{
    const uintptr_t heap_end = (uintptr_t)_sbrk(0);
    m->static_bytes = (uint32_t)((uintptr_t)&_ebss - (uintptr_t)&_sdata);
    m->heap_bytes = (uint32_t)(heap_end - (uintptr_t)&_end);
    m->stack_reserved = (uint32_t)(uintptr_t)&_Min_Stack_Size;
    m->stack_used = 0;
    m->stack_free = 0;
    if (painted_hi == 0U) {
        return;
    }
    /* The heap may have grown into the painted RAM since boot: start above it. */
    uintptr_t lo = align4(heap_end);
    if (lo < painted_lo) {
        lo = painted_lo;
    }
    if (lo > painted_hi) {
        lo = painted_hi;
    }
    const size_t untouched =
        mem_untouched_words((const uint32_t *)lo, (painted_hi - lo) / 4U, BOARD_STACK_PAINT);
    const uintptr_t deepest = lo + untouched * 4U;
    m->stack_used = (uint32_t)((uintptr_t)&_estack - deepest);
    m->stack_free = (uint32_t)(untouched * 4U);
}

/* LR4: the buses App/ gets are the HAL ones behind a mutex per transaction
 * (several tasks share them); the console has a mutex per write. */
static i2c_bus_t i2c_sensors_hal, i2c_sensors;
static spi_dev_t spi_flash_hal, spi_flash;
static bus_lock_i2c_t i2c_sensors_lock = { .inner = &i2c_sensors_hal,
                                           .timeout_ms = BOARD_BUS_LOCK_TIMEOUT_MS };
static bus_lock_spi_t spi_flash_lock = { .inner = &spi_flash_hal,
                                         .timeout_ms = BOARD_BUS_LOCK_TIMEOUT_MS };
static os_mutex_t console_lock;
static sys_clock_t clock_ms;
static gpio_line_t cam_reset;
static gpio_line_t cam_pwdn;
static gpio_line_t dbg_marker;
static bus_hal_gpio_t status_led_ctx = { BOARD_STATUS_LED_PORT, BOARD_STATUS_LED_PIN };
static gpio_line_t status_led;
static void micros_start(void);

void board_init(void)
{
    /* First, while the stack is still shallow. */
    stack_paint();
    micros_start();

    bus_hal_i2c_bind(&i2c_sensors_hal, &i2c_sensors_ctx);
    bus_hal_spi_bind(&spi_flash_hal, &spi_flash_ctx);
    /* Mutexes may be created before the scheduler starts; until then they do
     * not block (os.h). */
    i2c_sensors_lock.lock = os_mutex_create();
    spi_flash_lock.lock = os_mutex_create();
    console_lock = os_mutex_create();
    bus_lock_i2c_bind(&i2c_sensors, &i2c_sensors_lock);
    bus_lock_spi_bind(&spi_flash, &spi_flash_lock);
    bus_hal_clock_bind(&clock_ms);
    bus_hal_gpio_bind(&cam_reset, &cam_reset_ctx);
    bus_hal_gpio_bind(&cam_pwdn, &cam_pwdn_ctx);
    bus_hal_gpio_bind(&dbg_marker, &dbg_marker_ctx);

    /* LR5: LD2 is not in the CubeMX project (PA5 was free), so it is set up
     * here, off. GPIOA is clocked by MX_GPIO_Init(). */
    HAL_GPIO_WritePin(BOARD_STATUS_LED_PORT, BOARD_STATUS_LED_PIN, GPIO_PIN_RESET);
    const GPIO_InitTypeDef led = { .Pin = BOARD_STATUS_LED_PIN,
                                   .Mode = GPIO_MODE_OUTPUT_PP,
                                   .Pull = GPIO_NOPULL,
                                   .Speed = GPIO_SPEED_FREQ_LOW };
    HAL_GPIO_Init(BOARD_STATUS_LED_PORT, (GPIO_InitTypeDef *)&led);
    bus_hal_gpio_bind(&status_led, &status_led_ctx);

    /* CubeMX sets these levels too; repeat them so board_init() alone defines
     * a safe state: flash deselected, marker low. */
    HAL_GPIO_WritePin(BOARD_FLASH_CS_PORT, BOARD_FLASH_CS_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(BOARD_DBG_MARKER_PORT, BOARD_DBG_MARKER_PIN, GPIO_PIN_RESET);

    rx_stream = xStreamBufferCreate(BOARD_CONSOLE_RX_SIZE, 1);
    configASSERT(rx_stream != NULL);
    __HAL_UART_ENABLE_IT(BOARD_CONSOLE_UART, UART_IT_RXNE);
    HAL_NVIC_SetPriority(BOARD_CONSOLE_IRQn, BOARD_CONSOLE_IRQ_PRIORITY, 0);
    HAL_NVIC_EnableIRQ(BOARD_CONSOLE_IRQn);

    /* The interrupt starts only once App/ registers a handler. */
    button_init();
}

const i2c_bus_t *board_i2c_sensors(void)
{
    return &i2c_sensors;
}

static void i2c_half_bit(void)
{
    const uint64_t until = board_micros() + BOARD_I2C_HALF_BIT_US;
    while (board_micros() <= until) {
    }
}

static void i2c_drive(uint16_t pin, GPIO_PinState level)
{
    HAL_GPIO_WritePin(BOARD_I2C_PORT, pin, level);
    i2c_half_bit();
}

/*
 * A slave interrupted in the middle of a byte keeps SDA low until it has been
 * clocked to the end of it, and no reset of our peripheral gives it clocks.
 * Up to nine SCL pulses by hand, then a STOP.
 */
static void i2c_release_bus(void)
{
    GPIO_InitTypeDef pins = {
        .Pin = BOARD_I2C_SCL_PIN | BOARD_I2C_SDA_PIN,
        .Mode = GPIO_MODE_OUTPUT_OD,
        .Pull = GPIO_NOPULL, /* the pull-ups are on the sensor board */
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    BOARD_I2C_PORT_CLK_ENABLE();
    HAL_GPIO_WritePin(BOARD_I2C_PORT, pins.Pin, GPIO_PIN_SET);
    HAL_GPIO_Init(BOARD_I2C_PORT, &pins);
    i2c_half_bit();
    for (int i = 0; i < 9; i++) {
        if (HAL_GPIO_ReadPin(BOARD_I2C_PORT, BOARD_I2C_SDA_PIN) == GPIO_PIN_SET) {
            break;
        }
        i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_RESET);
        i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_SET);
    }
    i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_RESET);
    i2c_drive(BOARD_I2C_SDA_PIN, GPIO_PIN_RESET);
    i2c_drive(BOARD_I2C_SCL_PIN, GPIO_PIN_SET);
    i2c_drive(BOARD_I2C_SDA_PIN, GPIO_PIN_SET); /* STOP */
}

bus_status_t board_i2c_sensors_reset(void)
{
    /* The same mutex as the transfers: nobody talks to a bus being reset. */
    if (!os_mutex_take(i2c_sensors_lock.lock, BOARD_BUS_LOCK_TIMEOUT_MS)) {
        return BUS_ERR_BUSY;
    }
    (void)HAL_I2C_DeInit(BOARD_I2C_SENSORS);
    i2c_release_bus();
    /* HAL_I2C_Init gives the pins back to the peripheral and resets it. */
    const bus_status_t st = bus_hal_status(HAL_I2C_Init(BOARD_I2C_SENSORS));
    os_mutex_give(i2c_sensors_lock.lock);
    return st;
}

const spi_dev_t *board_spi_flash(void)
{
    return &spi_flash;
}

const sys_clock_t *board_clock(void)
{
    return &clock_ms;
}

uint32_t board_cycles(void)
{
    return DWT->CYCCNT;
}

uint32_t board_cycles_per_us(void)
{
    return SystemCoreClock / 1000000U;
}

/*
 * Microseconds from the DWT cycle counter, not from SysTick: the kernel takes
 * SysTick over in LR4. CYCCNT is 32 bits and wraps every 2^32 / 84 MHz = 51 s,
 * so every call adds the cycles since the previous one; the remainder below one
 * microsecond is kept. It must be called at least once per wrap: the main loop
 * (and later the tick hook) does it far more often.
 */
static uint32_t micros_last_cyc, micros_rest_cyc;
static uint64_t micros_us;

static void micros_start(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    micros_last_cyc = 0U;
    micros_rest_cyc = 0U;
    micros_us = 0U;
}

uint64_t board_micros(void)
{
    const uint32_t per_us = SystemCoreClock / 1000000U;
    /* Called from interrupts too: the update must not be split. */
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const uint32_t now = DWT->CYCCNT;
    micros_rest_cyc += now - micros_last_cyc; /* modulo 2^32: one wrap is fine */
    micros_last_cyc = now;
    micros_us += micros_rest_cyc / per_us;
    micros_rest_cyc %= per_us;
    const uint64_t us = micros_us;
    __set_PRIMASK(primask);
    return us;
}

const gpio_line_t *board_cam_reset(void)
{
    return &cam_reset;
}

const gpio_line_t *board_cam_pwdn(void)
{
    return &cam_pwdn;
}

const gpio_line_t *board_debug_marker(void)
{
    return &dbg_marker;
}

const gpio_line_t *board_status_led(void)
{
    return &status_led;
}

uint32_t board_ms_to_ticks(uint32_t ms)
{
    const uint64_t t = ((uint64_t)ms * configTICK_RATE_HZ + 999U) / 1000U;
    return t == 0U ? 1U : (uint32_t)t;
}

/* A fatal hook writes with interrupts off or from an exception: no mutex can
 * be waited for there, and whoever held it will never run again anyway. */
static bool console_can_lock(void)
{
    return console_lock != NULL && __get_IPSR() == 0U && __get_PRIMASK() == 0U;
}

void board_console_write(const char *buf, size_t len)
{
    if (__get_IPSR() != 0U || __get_PRIMASK() != 0U) {
        tx_drain_polling();
    }
    const bool locked = console_can_lock() && os_mutex_take(console_lock, OS_WAIT_FOREVER);
    /* Long writes go out in chunks: the HAL length is 16-bit. */
    while (len > 0U) {
        uint16_t chunk = len > UINT16_MAX ? UINT16_MAX : (uint16_t)len;
        (void)HAL_UART_Transmit(BOARD_CONSOLE_UART, (const uint8_t *)buf, chunk, HAL_MAX_DELAY);
        buf += chunk;
        len -= chunk;
    }
    if (locked) {
        os_mutex_give(console_lock);
    }
}

static TickType_t rx_ticks(uint32_t timeout_ms)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED || timeout_ms == 0U) {
        return 0U; /* nothing can arrive before the kernel runs */
    }
    if (timeout_ms == UINT32_MAX) {
        return portMAX_DELAY;
    }
    return (TickType_t)(((uint64_t)timeout_ms * configTICK_RATE_HZ + 999U) / 1000U);
}

int board_console_getc(uint32_t timeout_ms)
{
    if (rx_peeked >= 0) {
        const int byte = rx_peeked;
        rx_peeked = -1;
        return byte;
    }
    uint8_t byte = 0;
    if (xStreamBufferReceive(rx_stream, &byte, 1, rx_ticks(timeout_ms)) != 1U) {
        return -1;
    }
    return byte;
}

bool board_console_wait(uint32_t timeout_ms)
{
    if (rx_peeked < 0) {
        rx_peeked = board_console_getc(timeout_ms);
    }
    return rx_peeked >= 0;
}

uint32_t board_console_overflows(void)
{
    return rx_lost;
}

bus_status_t board_spi_flash_set_clock_div(uint16_t div)
{
    static const struct {
        uint16_t div;
        uint32_t prescaler;
    } table[] = {
        { 2, SPI_BAUDRATEPRESCALER_2 },     { 4, SPI_BAUDRATEPRESCALER_4 },
        { 8, SPI_BAUDRATEPRESCALER_8 },     { 16, SPI_BAUDRATEPRESCALER_16 },
        { 32, SPI_BAUDRATEPRESCALER_32 },   { 64, SPI_BAUDRATEPRESCALER_64 },
        { 128, SPI_BAUDRATEPRESCALER_128 }, { 256, SPI_BAUDRATEPRESCALER_256 },
    };
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].div == div) {
            if (!os_mutex_take(spi_flash_lock.lock, BOARD_BUS_LOCK_TIMEOUT_MS)) {
                return BUS_ERR_BUSY;
            }
            BOARD_SPI_FLASH->Init.BaudRatePrescaler = table[i].prescaler;
            const bus_status_t st = bus_hal_status(HAL_SPI_Init(BOARD_SPI_FLASH));
            os_mutex_give(spi_flash_lock.lock);
            return st;
        }
    }
    return BUS_ERR_PARAM;
}
