#include "aos.h"

#include <stdint.h>

#include "board.h"
#include "console.h"
#include "heartbeat.h"
#include "signals.h"

/* Stack sizes in bytes. uint32_t keeps the 4-byte alignment the port needs
 * without the FreeRTOS StackType_t in App/. */
#define HEARTBEAT_STACK_BYTES 512U
/* The Console runs the console commands for now, with the stack of the LR4
 * console task (3072 B; at most 1152 B used in the LR4 logs of docs/metrics). */
#define CONSOLE_STACK_BYTES 3072U

/* Pool of the large events: PRINT and LINE (docs/qp-design.md, pool 3). */
#define LARGE_POOL_LEN 12U
_Static_assert(sizeof(PrintEvt) >= sizeof(board_line_evt_t), "LINE must fit a PRINT block");

static QF_MPOOL_EL(PrintEvt) large_pool[LARGE_POOL_LEN];

static QSubscrList subscr_sto[MAX_PUB_SIG];

static QEvtPtr heartbeat_queue[4];
static uint32_t heartbeat_stack[HEARTBEAT_STACK_BYTES / sizeof(uint32_t)];

/* Lines from the interrupt, PRINTs of every task, TX_DONE and the start. */
static QEvtPtr console_queue[16];
static uint32_t console_stack[CONSOLE_STACK_BYTES / sizeof(uint32_t)];

void aos_start(void)
{
    QActive_psInit(subscr_sto, Q_DIM(subscr_sto));
    QF_poolInit(large_pool, sizeof large_pool, sizeof large_pool[0]);

    Heartbeat_ctor(board_status_led());
    QActive_setAttr(AO_Heartbeat, TASK_NAME_ATTR, "heartbeat");
    QActive_start(AO_Heartbeat, HEARTBEAT_PRIO, heartbeat_queue, Q_DIM(heartbeat_queue),
                  heartbeat_stack, sizeof heartbeat_stack, (void *)0);

    Console_ctor();
    QActive_setAttr(AO_Console, TASK_NAME_ATTR, "console");
    QActive_start(AO_Console, CONSOLE_PRIO, console_queue, Q_DIM(console_queue), console_stack,
                  sizeof console_stack, (void *)0);
}
