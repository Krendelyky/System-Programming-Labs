/*
 * Host implementation of Platform/board.h (allowed for tests/ by
 * docs/contracts.md): every getter returns a fake, the console goes to a buffer.
 * Lets App/ code that asks the board for its buses run unchanged on the host.
 */
#ifndef FAKE_BOARD_H
#define FAKE_BOARD_H

#include "board.h"
#include "fake_clock.h"
#include "fake_i2c.h"
#include "fake_spi.h"

#define FAKE_BOARD_CONSOLE 65536 /* a snap dump is ~39 KiB */
#define FAKE_GPIO_LOG      256 /* swcost pulses the marker 100 times */

typedef struct {
    gpio_line_t line;
    int level;
    size_t writes;
    int log[FAKE_GPIO_LOG];      /* levels in write order */
    uint32_t log_ms[FAKE_GPIO_LOG]; /* fake time of each write */
    const fake_clock_t *clock;
} fake_gpio_t;

extern fake_i2c_t fake_board_i2c;
extern fake_spi_t fake_board_spi;
extern fake_clock_t fake_board_clock;
extern fake_gpio_t fake_board_cam_reset, fake_board_cam_pwdn, fake_board_marker;
extern fake_gpio_t fake_board_led; /* LR5: LD2, board_status_led() */
extern char fake_board_console[FAKE_BOARD_CONSOLE];
extern size_t fake_board_console_len;
extern unsigned fake_board_init_calls;
extern uint16_t fake_board_spi_div;          /* last accepted divider, 4 after reset */
extern bus_status_t fake_board_camera_status; /* BUS_OK after reset        */
extern uint8_t fake_board_camera_fill;        /* every pixel of a capture  */
extern unsigned fake_board_captures;
extern uint32_t fake_board_cycles; /* what board_cycles() returns */
extern unsigned fake_board_i2c_resets;
extern uint32_t fake_board_overflows;         /* board_console_overflows()  */
extern const spi_dev_t *fake_board_flash;     /* NULL: fake_board_spi        */
extern uint64_t fake_board_extra_us;         /* added to fake time by board_micros() */
extern board_mem_t fake_board_mem;           /* what board_mem_read() reports */

/* LR5 console transmit ring (board_console_tx_*), same size as on the board. */
#define FAKE_BOARD_TX_SIZE 1024U
extern bool fake_board_tx_hold;      /* bytes stay pending until fake_board_tx_drain() */
extern size_t fake_board_tx_pending; /* bytes "in the ring": busy while not 0 */
extern unsigned fake_board_tx_waits; /* board_console_tx_wait() calls */
extern QActive *fake_board_tx_done_ao, *fake_board_lines_ao; /* who gets TX_DONE, LINE */
extern QSignal fake_board_tx_done_sig, fake_board_lines_sig;

extern uint32_t fake_board_button_lost; /* presses that found no event or no queue room */

/* An edge of B1, as the EXTI interrupt would report it; ignored without a handler.
 * An accepted press is posted as a board_button_evt_t to the AO of
 * board_button_to(). */
void fake_board_button(uint64_t t_us, bool pressed);

/* True if App/ registered a B1 handler. */
bool fake_board_button_enabled(void);

/* The fake UART has sent every pending byte (the ring is empty again). */
void fake_board_tx_drain(void);

/* LR5 step 7: the VSYNC interrupt. While the Camera waits for a frame,
 * fake_board_frame_start() posts the start (false if nobody waits);
 * fake_board_frame_status makes the next read return BUS_ERR_BUSY (too late)
 * once. The frame itself is board_camera_read(): fake_board_camera_status. */
extern QActive *fake_board_frame_ao; /* who gets the frame start */
extern bool fake_board_frame_waiting;
extern bus_status_t fake_board_frame_status;
bool fake_board_frame_start(void);

/* Fresh fakes, empty console. Call from setUp(). */
void fake_board_reset(void);

/* GPIO fake usable on its own; clock (may be NULL) timestamps the writes. */
void fake_gpio_init(fake_gpio_t *fake, int level, const fake_clock_t *clock);

#endif /* FAKE_BOARD_H */
