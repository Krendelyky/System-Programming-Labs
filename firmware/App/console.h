/*
 * Console (LR5): the active object that owns the console UART (FR-11).
 *
 * Input: the USART2 interrupt edits the bytes into lines and posts each line
 * as a LINE event (board_line_evt_t); the Console hands it to the line hook of
 * the product. Output: every other AO and task posts a PRINT event with one
 * line and never waits; the Console copies the lines into the transmit ring of
 * the board, which the TXE interrupt sends. TX_DONE says the ring is empty.
 *
 * States: idle (nothing to send) and sending. A PRINT that does not fit into
 * the ring, or arrives while older ones wait, is deferred (QActive_defer) and
 * recalled when there is room again. A full defer queue or an empty event pool
 * loses the line and counts it (console_print_lost).
 */
#ifndef APP_CONSOLE_H
#define APP_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "qpc.h"

/** Longest line of a PRINT event, without CR LF (docs/qp-design.md). */
#define CONSOLE_PRINT_MAX 96U

/** PRINTs that wait for room in the transmit ring. */
#define CONSOLE_DEFER_LEN 16U

/** One line for the console, CR LF added by the Console. */
typedef struct {
    QEvt super;
    QActive *notify; /* gets PRINT_NEXT once the line is in the ring (or lost); may be NULL */
    uint8_t len;     /* characters in text */
    char text[CONSOLE_PRINT_MAX];
} PrintEvt;

/** What the product does with the console. Both run in the Console AO. */
typedef struct {
    void (*start)(void);                          /* banner and first prompt */
    void (*line)(const char *text, bool too_long); /* one typed line */
    /* LR5 step 8: a reply event of another AO to a command (SNAP_DONE). */
    void (*event)(QEvt const *e);
} console_hooks_t;

extern QActive * const AO_Console;

/** Constructor: call once before QActive_start(). */
void Console_ctor(void);

/**
 * Called once the product is set up (any task): the Console runs hooks->start
 * and from then on takes typed lines. Bytes typed before are counted as lost
 * (board_console_overflows). hooks must stay valid.
 */
void console_start(const console_hooks_t *hooks);

/** One line from any task or AO (not from an interrupt): posted as PRINT, the
 *  caller never waits. Longer lines are cut to CONSOLE_PRINT_MAX. */
void console_print(const char *line);

/* LR5: the queue of deferred PRINTs, for QSTAT. */
QEQueue const *console_deferred(void);

/**
 * The same with a credit (LR5, dump and log of the Journal): once the line is
 * in the transmit ring, or lost inside the Console, notify gets the static
 * PRINT_NEXT, so a long reply keeps only one line in the Console queue. False
 * if the line could not even be posted (no event, full queue): no credit
 * follows, the caller tries again later. Before the AO runs (host tests) the
 * line goes straight to the board and nothing is posted.
 */
bool console_print_to(const char *line, QActive *notify);

/**
 * Raw output of the Console itself (the replies of the commands it runs):
 * straight into the transmit ring, waiting a tick at a time while the ring is
 * full. Only from the Console AO; until it runs (host tests), from anyone.
 */
void console_reply(const char *buf, size_t len);

/** PRINT lines lost since boot: no free event, full queue or defer queue. A
 *  line of console_print_to() that could not be posted is not counted: its
 *  sender sends it again. */
uint32_t console_print_lost(void);

#endif /* APP_CONSOLE_H */
