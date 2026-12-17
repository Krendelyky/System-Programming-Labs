#include "aos.h"

#include <stdint.h>

#include "board.h"
#include "heartbeat.h"
#include "signals.h"

/* Stack sizes in bytes. uint32_t keeps the 4-byte alignment the port needs
 * without the FreeRTOS StackType_t in App/. */
#define HEARTBEAT_STACK_BYTES 512U

static QSubscrList subscr_sto[MAX_PUB_SIG];

static QEvtPtr heartbeat_queue[4];
static uint32_t heartbeat_stack[HEARTBEAT_STACK_BYTES / sizeof(uint32_t)];

void aos_start(void)
{
    QActive_psInit(subscr_sto, Q_DIM(subscr_sto));

    Heartbeat_ctor(board_status_led());
    QActive_setAttr(AO_Heartbeat, TASK_NAME_ATTR, "heartbeat");
    QActive_start(AO_Heartbeat, HEARTBEAT_PRIO, heartbeat_queue, Q_DIM(heartbeat_queue),
                  heartbeat_stack, sizeof heartbeat_stack, (void *)0);
}
