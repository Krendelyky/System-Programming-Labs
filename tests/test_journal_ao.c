/*
 * Journal AO (LR5) on the fake flash: records written step by step, the frame
 * buffer of the camera, a full queue and a flash that fails for a while.
 */
#include <string.h>

#include "fake_board.h"
#include "fake_flash.h"
#include "journal_ao.h"
#include "qp_harness.h"
#include "signals.h"
#include "unity.h"

static fake_flash_t chip;
static journal_t j;
static settings_t settings;
static w25q_t settings_flash;
static uint8_t frame[19200];
static struct {
    unsigned steps;
} seen;

static void ran(void *ctx, uint64_t start_us, uint32_t spent_us)
{
    (void)ctx;
    (void)start_us;
    (void)spent_us;
    seen.steps++;
}

static const journal_meter_t meter = { ran, NULL };

/* The owner of the frame (the Camera on the board): counts STORE_DONE. */
static QActive owner;
static unsigned store_done;

static QState Owner_idle(QActive * const me, QEvt const * const e)
{
    (void)me;
    if (e->sig == STORE_DONE_SIG) {
        store_done++;
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}

static QState Owner_initial(QActive * const me, void const * const par)
{
    (void)me;
    (void)par;
    return Q_TRAN(&Owner_idle);
}

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    memset(&seen, 0, sizeof seen);
    fake_flash_init(&chip);
    TEST_ASSERT_EQUAL(BUS_OK, journal_init(&j, &chip.dev, board_clock()));
    chip.busy_polls = 3; /* every erase and program takes a few polls */
    TEST_ASSERT_EQUAL(BUS_OK, settings_open(&settings, &settings_flash, &chip.dev, board_clock()));
    const flash_cmd_product_t product = { &j, &settings, &settings_flash };
    flash_cmd_bind(&product);
    Journal_ctor(&j, &meter, NULL);
    qp_harness_start(AO_Journal, 7U, 16U);
    store_done = 0U;
    QActive_ctor(&owner, Q_STATE_CAST(&Owner_initial));
    qp_harness_start(&owner, 2U, 4U);
    for (size_t i = 0; i < sizeof frame; i++) {
        frame[i] = (uint8_t)i;
    }
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, chip.violations);
}

static event_t event(event_type_t type, int32_t value)
{
    return (event_t){ .type = type, .boot = j.boot, .t_us = 1000U, .value = value };
}

/* Runs the AO until the journal has nothing left to do (or the limit). */
static void settle(unsigned limit_ms)
{
    for (unsigned i = 0; i < limit_ms && !journal_idle(&j); i++) {
        qp_harness_tick(1);
    }
    qp_harness_tick(5);
}

static void test_a_record_is_written_and_the_journal_rests(void)
{
    const event_t e = event(EVENT_SENSOR_LOST, 0x1D);
    TEST_ASSERT_TRUE(journal_log(&e));
    (void)qp_harness_run();
    TEST_ASSERT_TRUE(seen.steps > 0U); /* the first step at once, no wait for a tick */
    settle(500);
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
    /* Idle: no poll is armed, nothing more happens. */
    const unsigned steps = seen.steps;
    qp_harness_tick(100);
    TEST_ASSERT_EQUAL_UINT(steps, seen.steps);
}

/* The frame goes back to the Camera (STORE_DONE) only once its record is
 * written: until then no new frame may be taken over it. */
static void test_the_frame_comes_back_when_its_record_is_written(void)
{
    const event_t e = event(EVENT_SHOCK, 3500);
    TEST_ASSERT_TRUE(journal_store(&e, frame, sizeof frame, &owner));
    qp_harness_tick(10);
    TEST_ASSERT_EQUAL_UINT(0, store_done);
    settle(5000);
    TEST_ASSERT_EQUAL_UINT(1, store_done);
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
    TEST_ASSERT_EQUAL_UINT32(sizeof frame, r.image_len);
    uint8_t px = 0;
    TEST_ASSERT_EQUAL(BUS_OK, journal_read_image(&j, &r, 300, &px, 1));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)300, px);
}

/* No picture: the frame is not touched. */
static void test_a_record_without_a_picture_leaves_the_frame_free(void)
{
    const event_t e = event(EVENT_SHOCK, 3500);
    TEST_ASSERT_TRUE(journal_store(&e, NULL, 0U, &owner));
    settle(500);
    TEST_ASSERT_EQUAL_UINT(0, store_done);
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
}

/* More records than journal.c queues: the rest are dropped and counted, as in
 * LR4; a dropped picture frees the frame at once. */
static void test_a_full_queue_drops_and_frees_the_frame(void)
{
    for (int i = 0; i < (int)JOURNAL_PENDING; i++) {
        const event_t e = event(EVENT_TILT, i);
        TEST_ASSERT_TRUE(journal_log(&e));
    }
    (void)qp_harness_run();
    const event_t e = event(EVENT_SHOCK, 3500);
    TEST_ASSERT_TRUE(journal_store(&e, frame, sizeof frame, &owner));
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(1, j.dropped);
    TEST_ASSERT_EQUAL_UINT(1, store_done); /* dropped: back at once */
    settle(5000);
    TEST_ASSERT_EQUAL_UINT32(JOURNAL_PENDING, j.written);
}

/* The flash fails: the Journal waits JOURNAL_RETRY_MS and goes on; the record
 * is not lost. */
static void test_a_flash_error_is_retried_later(void)
{
    chip.ops_until_failure = 0; /* every transaction fails from now on */
    const event_t e = event(EVENT_DOOR, 200);
    TEST_ASSERT_TRUE(journal_log(&e));
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(1, j.errors);
    qp_harness_tick(JOURNAL_RETRY_MS - 10U);
    TEST_ASSERT_EQUAL_UINT32(1, j.errors); /* nothing tried meanwhile */
    chip.ops_until_failure = -1;
    settle(JOURNAL_RETRY_MS + 1000U);
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
    TEST_ASSERT_EQUAL_UINT32(1, journal_count(&j));
}

static size_t count(const char *what)
{
    size_t n = 0;
    for (const char *p = fake_board_console; (p = strstr(p, what)) != NULL; p++) {
        n++;
    }
    return n;
}

/* dump: the header, 600 lines of 32 bytes, the CRC check; one line per credit
 * of the Console (here the credit comes at once). */
static void test_a_dump_answers_line_by_line(void)
{
    const event_t e = event(EVENT_SHOCK, 3500);
    TEST_ASSERT_TRUE(journal_store(&e, frame, sizeof frame, &owner));
    settle(5000);
    fake_board_reset();
    TEST_ASSERT_TRUE(journal_command(FLASH_CMD_DUMP, "0"));
    (void)qp_harness_run();
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "DUMP,n=0,len=19200,crc="));
    TEST_ASSERT_EQUAL_size_t(sizeof frame / 32U, count("\r\nD,"));
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "DUMP,end,OK\r\n"));
}

/* A command that comes while the flash works waits for the step to end: a
 * busy chip would not even answer its JEDEC ID. */
static void test_a_command_waits_for_the_flash(void)
{
    const event_t e = event(EVENT_DOOR, 200);
    TEST_ASSERT_TRUE(journal_log(&e));
    (void)qp_harness_run();
    TEST_ASSERT_FALSE(journal_idle(&j));
    fake_board_reset();
    fake_board_flash = &chip.dev; /* spi_id asks the chip of the board */
    TEST_ASSERT_TRUE(journal_command(FLASH_CMD_SPI_ID, NULL));
    (void)qp_harness_run();
    TEST_ASSERT_NULL(strstr(fake_board_console, "CAP,w25q32_jedec"));
    settle(5000);
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CAP,w25q32_jedec,OK,jedec=EF4016"));
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
}

/* The settings live in the flash: a change is stored there by the Journal. */
static void test_a_setting_is_stored(void)
{
    TEST_ASSERT_TRUE(journal_command(FLASH_CMD_SETTINGS, "disarm"));
    (void)qp_harness_run();
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CFG,OK,mode=cargo,armed=0"));
    chip.busy_left = 0; /* the program is over */
    settings_t back;
    TEST_ASSERT_EQUAL(BUS_OK, settings_load(&back, &settings_flash));
    TEST_ASSERT_FALSE(back.cfg.armed);
}

/* A record that comes during a reply waits in the queue and is written after. */
static void test_a_record_during_a_reply_is_written_after(void)
{
    TEST_ASSERT_TRUE(journal_command(FLASH_CMD_SETTINGS, "config"));
    const event_t e = event(EVENT_TILT, 70);
    TEST_ASSERT_TRUE(journal_log(&e));
    (void)qp_harness_run();
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CFG,shock_mg="));
    settle(5000);
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
}

/* LR5 step 6: the start-up of the flash in opening; the READY carries the
 * counts, the boot number and the settings, and the spare slot is erased at
 * once, as the logger of LR4 did at boot. */
static QActive asker;
static ReadyEvt asked; /* the JOURNAL_READY it got */
static unsigned readies;

static QState Asker_idle(QActive * const me, QEvt const * const e)
{
    (void)me;
    if (e->sig == JOURNAL_READY_SIG) {
        asked = *Q_EVT_CAST(ReadyEvt);
        readies++;
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}

static QState Asker_initial(QActive * const me, void const * const par)
{
    (void)me;
    (void)par;
    return Q_TRAN(&Asker_idle);
}

static void open_flash(void *ctx, selftest_count_t *c, uint32_t *boot, config_t *cfg)
{
    (void)ctx;
    c->pass++;
    TEST_ASSERT_EQUAL(BUS_OK, journal_init(&j, &chip.dev, board_clock()));
    *boot = j.boot;
    *cfg = settings.cfg;
    cfg->armed = false;
}

static const journal_startup_t open_hook = { open_flash, NULL };

static void test_the_start_up_opens_the_journal(void)
{
    qp_harness_reset();
    Journal_ctor(&j, &meter, &open_hook);
    qp_harness_start(AO_Journal, 7U, 16U);
    QActive_ctor(&asker, Q_STATE_CAST(&Asker_initial));
    qp_harness_start(&asker, 1U, 4U);
    readies = 0;
    const uint32_t boot_before = j.boot;

    StartEvt *s = Q_NEW(StartEvt, JOURNAL_START_SIG);
    s->reply_to = &asker;
    QACTIVE_POST(AO_Journal, &s->super, (void *)0);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT(1, readies);
    TEST_ASSERT_EQUAL_UINT16(1, asked.pass);
    TEST_ASSERT_EQUAL_UINT32(boot_before + 1U, asked.boot);
    TEST_ASSERT_FALSE(asked.cfg.armed);
    TEST_ASSERT_TRUE(seen.steps > 0U); /* the spare slot is being erased */
    settle(5000);
    TEST_ASSERT_TRUE(journal_idle(&j));
}

/* INCIDENT: a sensor lost or back is the Journal's to record; an incident is
 * left to the Camera, which records it with its picture. */
static void test_incidents_are_left_to_the_camera(void)
{
    IncidentEvt *i = Q_NEW(IncidentEvt, INCIDENT_SIG);
    i->event = event(EVENT_SENSOR_LOST, 0x1D);
    QACTIVE_PUBLISH(&i->super, (void *)0);
    i = Q_NEW(IncidentEvt, INCIDENT_SIG);
    i->event = event(EVENT_SHOCK, 3500);
    QACTIVE_PUBLISH(&i->super, (void *)0);
    settle(5000);
    TEST_ASSERT_EQUAL_UINT32(1, j.written);
    journal_record_t r;
    TEST_ASSERT_EQUAL(BUS_OK, journal_get(&j, 0, &r));
    TEST_ASSERT_EQUAL(EVENT_SENSOR_LOST, r.event.type);
}

/* A flood of commands while the flash works: the defer queue keeps what fits
 * (JOURNAL_DEFER_LEN and the front), the rest is dropped and counted; the
 * commands kept are answered once the flash rests. */
static void test_commands_that_do_not_fit_are_counted(void)
{
    const uint32_t before = journal_commands_dropped();
    const event_t e = event(EVENT_DOOR, 200);
    TEST_ASSERT_TRUE(journal_log(&e));
    (void)qp_harness_run();
    TEST_ASSERT_FALSE(journal_idle(&j));
    fake_board_reset();
    fake_board_flash = &chip.dev;
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_TRUE(journal_command(FLASH_CMD_SPI_ID, NULL));
    }
    (void)qp_harness_run();
    const uint32_t dropped = journal_commands_dropped() - before;
    TEST_ASSERT_EQUAL_UINT32(6U - (JOURNAL_DEFER_LEN + 1U), dropped);
    settle(5000);
    size_t answers = 0;
    for (const char *q = fake_board_console; (q = strstr(q, "CAP,w25q32_jedec,OK")) != NULL; q++) {
        answers++;
    }
    TEST_ASSERT_EQUAL_size_t(JOURNAL_DEFER_LEN + 1U, answers);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_record_is_written_and_the_journal_rests);
    RUN_TEST(test_the_frame_comes_back_when_its_record_is_written);
    RUN_TEST(test_a_record_without_a_picture_leaves_the_frame_free);
    RUN_TEST(test_a_full_queue_drops_and_frees_the_frame);
    RUN_TEST(test_a_flash_error_is_retried_later);
    RUN_TEST(test_a_dump_answers_line_by_line);
    RUN_TEST(test_a_command_waits_for_the_flash);
    RUN_TEST(test_a_setting_is_stored);
    RUN_TEST(test_a_record_during_a_reply_is_written_after);
    RUN_TEST(test_the_start_up_opens_the_journal);
    RUN_TEST(test_incidents_are_left_to_the_camera);
    RUN_TEST(test_commands_that_do_not_fit_are_counted);
    return UNITY_END();
}
