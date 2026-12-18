/*
 * I2cBus AO (LR5): the owner of I2C1 serves requests one by one and, after
 * I2C_BUS_FAILURES failed exchanges in a row, resets the bus and answers at
 * once with BUS_ERR_BUSY until its recover time event.
 */
#include <string.h>

#include "board.h"
#include "fake_board.h"
#include "i2c_bus.h"
#include "qp_harness.h"
#include "sensor_fixtures.h"
#include "signals.h"
#include "unity.h"

#define i2c fake_board_i2c

/* A client that keeps the replies it gets. */
typedef struct {
    QActive super;
    I2cDoneEvt done[8];
    size_t count;
    ReadyEvt ready; /* the I2C_READY of the start-up */
    size_t readies;
} Client;

static Client client;

static QState Client_on(Client * const me, QEvt const * const e)
{
    if (e->sig == I2C_DONE_SIG) {
        me->done[me->count % 8U] = *Q_EVT_CAST(I2cDoneEvt);
        me->count++;
        return Q_HANDLED();
    }
    if (e->sig == I2C_READY_SIG) {
        me->ready = *Q_EVT_CAST(ReadyEvt);
        me->readies++;
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}

static QState Client_initial(Client * const me, void const * const par)
{
    Q_UNUSED_PAR(me);
    Q_UNUSED_PAR(par);
    return Q_TRAN(&Client_on);
}

static const I2cDoneEvt *last(void)
{
    TEST_ASSERT_TRUE(client.count > 0U);
    return &client.done[(client.count - 1U) % 8U];
}

static void request(uint8_t op)
{
    I2cReqEvt *r = Q_NEW(I2cReqEvt, I2C_REQ_SIG);
    r->reply_to = &client.super;
    r->op = op;
    r->req_us = 1234U;
    QACTIVE_POST(AO_I2cBus, &r->super, (void *)0);
    (void)qp_harness_run();
}

static void add_lsm303d(void)
{
    fake_i2c_device_t *acc = fake_i2c_add(&i2c, BOARD_ADDR_LSM303D);
    acc->st_auto_increment = true;
    acc->regs[0x0F] = LSM303D_WHO_AM_I;
    static const uint8_t one_g_on_z[] = { 0x00, 0x00, 0x00, 0x00, 0x02, 0x10 };
    fake_i2c_set(acc, 0x28, one_g_on_z, sizeof one_g_on_z);
    acc->regs[0x27] = 0x08; /* STATUS_A: a new sample is ready */
}

void setUp(void)
{
    fake_board_reset();
    qp_harness_reset();
    I2cBus_ctor(&i2c.bus, NULL);
    qp_harness_start(AO_I2cBus, 9U, 8U);
    client.count = 0;
    client.readies = 0;
    QActive_ctor(&client.super, Q_STATE_CAST(&Client_initial));
    qp_harness_start(&client.super, 1U, 8U);
}

void tearDown(void) {}

static void test_a_read_comes_back_with_the_sample(void)
{
    add_lsm303d();
    request(I2C_BUS_ACC_INIT);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, last()->status);
    request(I2C_BUS_ACCEL);
    const I2cDoneEvt *d = last();
    TEST_ASSERT_EQUAL_UINT8(I2C_BUS_ACCEL, d->op);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, d->status);
    TEST_ASSERT_TRUE(d->fresh);
    TEST_ASSERT_EQUAL_INT32(1000, d->v.z);
    TEST_ASSERT_EQUAL_UINT64(1234U, d->req_us); /* echoed for the wait metric */
}

/* Requests are served in the order they came, each with its own reply. */
static void test_requests_are_served_in_order(void)
{
    add_lsm303d();
    request(I2C_BUS_ACC_INIT);
    I2cReqEvt *a = Q_NEW(I2cReqEvt, I2C_REQ_SIG);
    a->reply_to = &client.super;
    a->op = I2C_BUS_ACCEL;
    I2cReqEvt *m = Q_NEW(I2cReqEvt, I2C_REQ_SIG);
    m->reply_to = &client.super;
    m->op = I2C_BUS_MAG;
    QACTIVE_POST(AO_I2cBus, &a->super, (void *)0);
    QACTIVE_POST(AO_I2cBus, &m->super, (void *)0);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT32(3, client.count);
    TEST_ASSERT_EQUAL_UINT8(I2C_BUS_ACCEL, client.done[1].op);
    TEST_ASSERT_EQUAL_UINT8(I2C_BUS_MAG, client.done[2].op);
}

/* Three NACKs in a row: reset, then every request is refused at once without
 * touching the bus, until the recover time event brings serving back. */
static void test_failures_in_a_row_reset_the_bus(void)
{
    request(I2C_BUS_ACC_INIT); /* nobody answers: NACK */
    request(I2C_BUS_ACC_INIT);
    TEST_ASSERT_EQUAL_UINT(0, fake_board_i2c_resets);
    request(I2C_BUS_ACC_INIT);
    TEST_ASSERT_EQUAL_UINT8(BUS_ERR_NACK, last()->status);
    TEST_ASSERT_EQUAL_UINT(1, fake_board_i2c_resets);

    const size_t exchanges = i2c.count;
    request(I2C_BUS_GYRO);
    TEST_ASSERT_EQUAL_UINT8(BUS_ERR_BUSY, last()->status);
    TEST_ASSERT_EQUAL_size_t(exchanges, i2c.count);

    qp_harness_tick(I2C_BUS_RECOVER_MS);
    add_lsm303d();
    request(I2C_BUS_ACC_INIT);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, last()->status);
    TEST_ASSERT_TRUE(i2c.count > exchanges);
}

/* A success in between clears the count: an absent device among working ones
 * does not reset the bus. */
static void test_a_success_clears_the_failures(void)
{
    add_lsm303d();
    request(I2C_BUS_GYRO_INIT); /* no L3GD20: NACK */
    request(I2C_BUS_GYRO_INIT);
    request(I2C_BUS_ACC_INIT);
    request(I2C_BUS_GYRO_INIT);
    request(I2C_BUS_GYRO_INIT);
    TEST_ASSERT_EQUAL_UINT(0, fake_board_i2c_resets);
}

/* BMP180: three exchanges. The bus never waits for the conversion: the reply
 * says how long the client must wait before it asks again. */
static void test_a_barometer_measurement_takes_three_exchanges(void)
{
    (void)fixture_bmp180(&i2c);
    request(I2C_BUS_BARO_INIT);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, last()->status);

    request(I2C_BUS_BARO_START);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, last()->status);
    TEST_ASSERT_FALSE(last()->done);
    TEST_ASSERT_TRUE(last()->wait_ms > 0U); /* temperature: 5 ms */
    fake_board_clock.now_ms += last()->wait_ms;

    request(I2C_BUS_BARO_COLLECT);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, last()->status);
    TEST_ASSERT_FALSE(last()->done); /* the pressure conversion runs now */
    TEST_ASSERT_TRUE(last()->wait_ms > 0U);
    fake_board_clock.now_ms += last()->wait_ms;

    request(I2C_BUS_BARO_COLLECT);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, last()->status);
    TEST_ASSERT_TRUE(last()->done);
    TEST_ASSERT_EQUAL_UINT32(0, last()->wait_ms);
    TEST_ASSERT_EQUAL_INT32(150, last()->air.temperature_dc);
}

/* Asked too early, the BMP180 is not touched and the reply says how long is left. */
static void test_collecting_too_early_waits_again(void)
{
    (void)fixture_bmp180(&i2c);
    request(I2C_BUS_BARO_INIT);
    request(I2C_BUS_BARO_START);
    const size_t exchanges = i2c.count;
    request(I2C_BUS_BARO_COLLECT);
    TEST_ASSERT_EQUAL_UINT8(BUS_OK, last()->status);
    TEST_ASSERT_FALSE(last()->done);
    TEST_ASSERT_TRUE(last()->wait_ms > 0U);
    TEST_ASSERT_EQUAL_size_t(exchanges, i2c.count);
}

static void test_collecting_without_a_start_is_a_parameter_error(void)
{
    (void)fixture_bmp180(&i2c);
    request(I2C_BUS_BARO_INIT);
    request(I2C_BUS_BARO_COLLECT);
    TEST_ASSERT_EQUAL_UINT8(BUS_ERR_PARAM, last()->status);
}

static void test_an_unknown_operation_is_a_parameter_error(void)
{
    request(I2C_BUS_OP_COUNT);
    TEST_ASSERT_EQUAL_UINT8(BUS_ERR_PARAM, last()->status);
}

/* LR5 step 6: the start-up of the product runs in the bus, one step. */
static unsigned startup_runs;

static void startup(void *ctx, selftest_count_t *c)
{
    (void)ctx;
    startup_runs++;
    c->pass += 9U;
    c->fail += 1U;
}

static const i2c_bus_startup_t startup_hook = { startup, NULL };

static void test_the_start_up_runs_once_then_the_bus_serves(void)
{
    qp_harness_reset();
    I2cBus_ctor(&i2c.bus, &startup_hook);
    qp_harness_start(AO_I2cBus, 9U, 8U);
    QActive_ctor(&client.super, Q_STATE_CAST(&Client_initial));
    qp_harness_start(&client.super, 1U, 8U);
    add_lsm303d();
    startup_runs = 0;

    request(I2C_BUS_ACC_INIT); /* too early: refused, no exchange */
    TEST_ASSERT_EQUAL(BUS_ERR_BUSY, last()->status);
    TEST_ASSERT_EQUAL_size_t(0, i2c.count);

    StartEvt *s = Q_NEW(StartEvt, I2C_START_SIG);
    s->reply_to = &client.super;
    QACTIVE_POST(AO_I2cBus, &s->super, (void *)0);
    (void)qp_harness_run();
    TEST_ASSERT_EQUAL_UINT(1, startup_runs);
    TEST_ASSERT_EQUAL_size_t(1, client.readies);
    TEST_ASSERT_EQUAL_UINT16(9, client.ready.pass);
    TEST_ASSERT_EQUAL_UINT16(1, client.ready.fail);

    request(I2C_BUS_ACC_INIT);
    TEST_ASSERT_EQUAL(BUS_OK, last()->status);
}

/* LR5 step 7: the light of the camera is one SCCB exchange of the bus. */
static void test_the_camera_exposure_is_read(void)
{
    fake_i2c_device_t *cam = fake_i2c_add(&i2c, BOARD_ADDR_OV7670);
    cam->regs[0x00] = 0x00; /* GAIN: x1 */
    cam->regs[0x04] = 0x01; /* COM1: AEC[1:0] */
    cam->regs[0x10] = 0x20; /* AECH */
    cam->regs[0x07] = 0x00; /* AECHH */
    request(I2C_BUS_CAM_EXPOSURE);
    TEST_ASSERT_EQUAL(BUS_OK, last()->status);
    TEST_ASSERT_TRUE(last()->darkness > 0U);
}

/* LR5 step 8: a console command runs in one step of the bus; its reply goes
 * to the console line by line, each on the credit of the previous one. */
static void command(uint8_t op, uint8_t arg)
{
    I2cCmdEvt *c = Q_NEW(I2cCmdEvt, I2C_CMD_SIG);
    c->op = op;
    c->arg = arg;
    QACTIVE_POST(AO_I2cBus, &c->super, (void *)0);
    (void)qp_harness_run();
}

static void test_a_console_command_runs_in_the_bus(void)
{
    command(I2C_CMD_BAD_ADDR, 0U);
    TEST_ASSERT_EQUAL_STRING("CAP,i2c_bad_addr,NACK,addr=0x50,err=NACK\r\n", fake_board_console);
}

static void test_a_reply_of_several_lines_goes_out_whole(void)
{
    command(I2C_CMD_SCCB, 0U); /* no camera: both ID lines fail */
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "ov7670_pid"));
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "ov7670_ver"));
    command(I2C_CMD_BAD_ADDR, 0U); /* the reply is over: the next command runs */
    TEST_ASSERT_NOT_NULL(strstr(fake_board_console, "CAP,i2c_bad_addr"));
    TEST_ASSERT_NULL(strstr(fake_board_console, "busy"));
}

static void test_a_command_in_fault_is_refused(void)
{
    for (unsigned i = 0; i < I2C_BUS_FAILURES; i++) {
        request(I2C_BUS_ACCEL); /* no device: every exchange fails */
    }
    command(I2C_CMD_CAM_EXP, 0U);
    TEST_ASSERT_EQUAL_STRING("i2c busy, command dropped\r\n", fake_board_console);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_read_comes_back_with_the_sample);
    RUN_TEST(test_requests_are_served_in_order);
    RUN_TEST(test_failures_in_a_row_reset_the_bus);
    RUN_TEST(test_a_success_clears_the_failures);
    RUN_TEST(test_a_barometer_measurement_takes_three_exchanges);
    RUN_TEST(test_collecting_too_early_waits_again);
    RUN_TEST(test_collecting_without_a_start_is_a_parameter_error);
    RUN_TEST(test_an_unknown_operation_is_a_parameter_error);
    RUN_TEST(test_the_start_up_runs_once_then_the_bus_serves);
    RUN_TEST(test_the_camera_exposure_is_read);
    RUN_TEST(test_a_console_command_runs_in_the_bus);
    RUN_TEST(test_a_reply_of_several_lines_goes_out_whole);
    RUN_TEST(test_a_command_in_fault_is_refused);
    return UNITY_END();
}
