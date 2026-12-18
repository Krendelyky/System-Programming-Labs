/*
 * Console AO (LR5) on the host. QP/C runs with its POSIX-QV port: the AO is
 * started with QActive_start() (so console_print() posts to its queue), and
 * run() takes the queued events one by one, as QF_run() would, without the
 * QF_run() thread. The fake transmit ring is infinitely fast unless a test
 * sets fake_board_tx_hold; then it stays busy until fake_board_tx_drain().
 */
#include <string.h>

#include "console.h"
#include "fake_board.h"
#include "signals.h"
#include "unity.h"

#define TEST_CONSOLE_PRIO 3U

static QF_MPOOL_EL(PrintEvt) pool[12]; /* as in aos.c */
static QEvtPtr queue[16];
static const QEvt tx_done = QEVT_INITIALIZER(TX_DONE_SIG);

/* LR5 step 6: who sends lines with a credit (the Journal on the board). Only
 * its queue is used: the tests count the PRINT_NEXTs in it. */
static QActive reader;
static QEvtPtr reader_queue[4];

static QState Reader_idle(QActive * const me, QEvt const * const e)
{
    (void)me;
    (void)e;
    return Q_SUPER(&QHsm_top);
}

static QState Reader_initial(QActive * const me, void const * const par)
{
    (void)me;
    (void)par;
    return Q_TRAN(&Reader_idle);
}

/* PRINT_NEXTs the reader got since the last call. */
static unsigned credits(void)
{
    unsigned n = 0;
    while (!QEQueue_isEmpty(&reader.eQueue)) {
        QEvt const *e = QActive_get_(&reader);
        TEST_ASSERT_EQUAL(PRINT_NEXT_SIG, e->sig);
        QF_gc(e);
        n++;
    }
    return n;
}

/* What the initial transition registered (setUp resets the fakes). */
static QActive *started_tx_done_ao;
static QSignal started_tx_done_sig;

static char lines[4][BOARD_CONSOLE_LINE_MAX];
static bool lines_too_long[4];
static unsigned line_count, start_count;

static void on_start(void)
{
    start_count++;
    console_reply("> ", 2U);
}

static void on_line(const char *text, bool too_long)
{
    TEST_ASSERT_LESS_THAN_UINT(4, line_count);
    strcpy(lines[line_count], text);
    lines_too_long[line_count] = too_long;
    line_count++;
}

static const console_hooks_t hooks = { .start = on_start, .line = on_line };

/* Dispatches the queued events, oldest first. Returns how many. */
static unsigned run(void)
{
    unsigned n = 0;
    while (!QEQueue_isEmpty(&AO_Console->eQueue)) {
        QEvt const *e = QActive_get_(AO_Console);
        QASM_DISPATCH(&AO_Console->super, e, AO_Console->prio);
        QF_gc(e);
        n++;
    }
    return n;
}

/* The UART has sent everything: the interrupt posts TX_DONE. */
static void tx_finished(void)
{
    fake_board_tx_drain();
    QACTIVE_POST(AO_Console, &tx_done, NULL);
    (void)run();
}

static void post_line(const char *text, bool too_long)
{
    board_line_evt_t *e = Q_NEW(board_line_evt_t, LINE_SIG);
    e->len = (uint8_t)strlen(text);
    e->too_long = too_long;
    strcpy(e->text, text);
    QACTIVE_POST(AO_Console, &e->super, NULL);
}

void setUp(void)
{
    fake_board_reset();
    memset(lines, 0, sizeof lines);
    memset(lines_too_long, 0, sizeof lines_too_long);
    line_count = 0;
    start_count = 0;
}

/* Every test leaves the Console idle, with nothing deferred. */
void tearDown(void)
{
    tx_finished();
    TEST_ASSERT_TRUE(QEQueue_isEmpty(&AO_Console->eQueue));
}

static void test_initial_transition_takes_tx_done(void)
{
    TEST_ASSERT_EQUAL_PTR(AO_Console, started_tx_done_ao);
    TEST_ASSERT_EQUAL(TX_DONE_SIG, started_tx_done_sig);
}

/* A PRINT becomes the line and CR LF in the transmit ring. */
static void test_print_goes_out_with_cr_lf(void)
{
    console_print("EVT t_us=1 name=shock");
    TEST_ASSERT_EQUAL_STRING("", fake_board_console); /* the caller never writes */
    TEST_ASSERT_EQUAL_UINT(1, run());
    TEST_ASSERT_EQUAL_STRING("EVT t_us=1 name=shock\r\n", fake_board_console);
}

static void test_long_print_is_cut(void)
{
    char line[CONSOLE_PRINT_MAX + 20U];
    memset(line, 'x', sizeof line - 1U);
    line[sizeof line - 1U] = '\0';
    console_print(line);
    (void)run();
    TEST_ASSERT_EQUAL_size_t(CONSOLE_PRINT_MAX + 2U, fake_board_console_len);
    TEST_ASSERT_EQUAL_STRING("\r\n", &fake_board_console[CONSOLE_PRINT_MAX]);
}

/* No room in the ring: the PRINTs are deferred and go out in order once the
 * UART has sent the rest (TX_DONE). */
static void test_prints_wait_for_room_in_order(void)
{
    fake_board_tx_hold = true;
    fake_board_tx_pending = FAKE_BOARD_TX_SIZE - 10U;
    console_print("first line"); /* 12 bytes with CR LF: does not fit */
    console_print("two");        /* would fit, but waits behind the first */
    (void)run();
    TEST_ASSERT_EQUAL_STRING("", fake_board_console);

    tx_finished();
    TEST_ASSERT_EQUAL_STRING("first line\r\ntwo\r\n", fake_board_console);
}

/* Lines that find no free event are lost and counted, the rest wait. */
static void test_lost_prints_are_counted(void)
{
    const uint32_t lost = console_print_lost();
    fake_board_tx_hold = true;
    fake_board_tx_pending = FAKE_BOARD_TX_SIZE;
    for (int i = 0; i < 12; i++) {
        console_print("line");
    }
    (void)run();
    /* 12 events, two of them kept for the typed lines. */
    TEST_ASSERT_EQUAL_UINT32(lost + 2U, console_print_lost());

    tx_finished();
    size_t count = 0;
    for (const char *p = fake_board_console; (p = strstr(p, "line\r\n")) != NULL; p++) {
        count++;
    }
    TEST_ASSERT_EQUAL_size_t(10, count);
}

/* TX_DONE while nothing is being sent changes nothing. */
static void test_tx_done_when_idle_is_ignored(void)
{
    QACTIVE_POST(AO_Console, &tx_done, NULL);
    TEST_ASSERT_EQUAL_UINT(1, run());
    console_print("ok");
    (void)run();
    TEST_ASSERT_EQUAL_STRING("ok\r\n", fake_board_console);
}

/* The start runs the start hook in the Console and only then asks the board
 * for the typed lines; each line goes to the line hook. */
static void test_start_then_lines(void)
{
    console_start(&hooks);
    TEST_ASSERT_EQUAL_UINT(0, start_count); /* posted, not run by the caller */
    (void)run();
    TEST_ASSERT_EQUAL_UINT(1, start_count);
    TEST_ASSERT_EQUAL_STRING("> ", fake_board_console);
    TEST_ASSERT_EQUAL_PTR(AO_Console, fake_board_lines_ao);
    TEST_ASSERT_EQUAL(LINE_SIG, fake_board_lines_sig);

    post_line("uart", false);
    post_line("0123456789012345678901234567890", true);
    (void)run();
    TEST_ASSERT_EQUAL_UINT(2, line_count);
    TEST_ASSERT_EQUAL_STRING("uart", lines[0]);
    TEST_ASSERT_FALSE(lines_too_long[0]);
    TEST_ASSERT_TRUE(lines_too_long[1]);
}

/* A reply longer than the room left waits a tick at a time, nothing is lost. */
static void test_reply_waits_for_room(void)
{
    fake_board_tx_hold = true;
    fake_board_tx_pending = FAKE_BOARD_TX_SIZE - 4U;
    console_reply("0123456789", 10U);
    TEST_ASSERT_EQUAL_STRING("0123456789", fake_board_console);
    TEST_ASSERT_EQUAL_UINT(1, fake_board_tx_waits);
}

/* A line with a credit: the sender hears of it once the line is in the ring. */
static void test_a_credit_follows_the_line(void)
{
    TEST_ASSERT_TRUE(console_print_to("D,00000,A0A1", &reader));
    TEST_ASSERT_EQUAL_UINT(0, credits());
    (void)run();
    TEST_ASSERT_EQUAL_STRING("D,00000,A0A1\r\n", fake_board_console);
    TEST_ASSERT_EQUAL_UINT(1, credits());
}

/* No room: the credit waits with the line, so the sender never has more than
 * one line in the Console. */
static void test_a_waiting_line_keeps_its_credit(void)
{
    fake_board_tx_hold = true;
    fake_board_tx_pending = FAKE_BOARD_TX_SIZE - 4U;
    TEST_ASSERT_TRUE(console_print_to("LOG,count=3", &reader));
    (void)run();
    TEST_ASSERT_EQUAL_UINT(0, credits());
    tx_finished();
    TEST_ASSERT_EQUAL_STRING("LOG,count=3\r\n", fake_board_console);
    TEST_ASSERT_EQUAL_UINT(1, credits());
}

int main(void)
{
    QF_init();
    QF_poolInit(pool, sizeof pool, sizeof pool[0]);
    fake_board_reset();
    Console_ctor();
    QActive_start(AO_Console, TEST_CONSOLE_PRIO, queue, Q_DIM(queue), (void *)0, 0U, (void *)0);
    started_tx_done_ao = fake_board_tx_done_ao;
    started_tx_done_sig = fake_board_tx_done_sig;
    QActive_ctor(&reader, Q_STATE_CAST(&Reader_initial));
    QActive_start(&reader, 7U, reader_queue, Q_DIM(reader_queue), (void *)0, 0U, (void *)0);

    UNITY_BEGIN();
    RUN_TEST(test_initial_transition_takes_tx_done);
    RUN_TEST(test_print_goes_out_with_cr_lf);
    RUN_TEST(test_long_print_is_cut);
    RUN_TEST(test_prints_wait_for_room_in_order);
    RUN_TEST(test_lost_prints_are_counted);
    RUN_TEST(test_tx_done_when_idle_is_ignored);
    RUN_TEST(test_start_then_lines);
    RUN_TEST(test_reply_waits_for_room);
    RUN_TEST(test_a_credit_follows_the_line);
    RUN_TEST(test_a_waiting_line_keeps_its_credit);
    return UNITY_END();
}
