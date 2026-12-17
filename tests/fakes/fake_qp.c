/*
 * Callbacks QP/C needs on the host (LR5). The AOs run under the POSIX-QV port
 * of QP/C; tests dispatch events to them directly and never call QF_run().
 */
#include <stdio.h>
#include <stdlib.h>

#include "qpc.h"
#include "unity.h"

void QF_onStartup(void)
{
}

void QF_onCleanup(void)
{
}

void QF_onClockTick(void)
{
}

/* A broken QP contract fails the test with the module and the number, as the
 * board prints them in its FATAL line. */
Q_NORETURN Q_onError(char const * const module, int_t const id)
{
    char msg[64];
    (void)snprintf(msg, sizeof msg, "QP error %s:%d", module, (int)id);
    TEST_FAIL_MESSAGE(msg);
    abort(); /* TEST_FAIL returns through longjmp; never reached */
}
