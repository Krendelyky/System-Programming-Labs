/*
 * Signals of the active objects (LR5). One list for the whole product, so a
 * signal number means the same thing in every AO.
 *
 * Published signals (QACTIVE_PUBLISH) come first, below MAX_PUB_SIG: the
 * subscriber table has MAX_PUB_SIG entries. Signals sent directly to one AO
 * (QACTIVE_POST, time events) follow.
 */
#ifndef APP_SIGNALS_H
#define APP_SIGNALS_H

#include "qpc.h"

enum AppSignals {
    /* ---------------------------------------------------------- published */
    MAX_PUB_SIG = Q_USER_SIG,

    /* ------------------------------------------------- posted to one AO */
    HEARTBEAT_TICK_SIG = MAX_PUB_SIG, /* time event of Heartbeat */
    PRINT_SIG,         /* any AO or task -> Console: one line (PrintEvt) */
    LINE_SIG,          /* ISR USART2 -> Console: typed line (board_line_evt_t) */
    TX_DONE_SIG,       /* ISR USART2 -> Console: transmit ring empty, static */
    CONSOLE_START_SIG, /* product set up -> Console: banner, then take lines */

    MAX_SIG
};

#endif /* APP_SIGNALS_H */
