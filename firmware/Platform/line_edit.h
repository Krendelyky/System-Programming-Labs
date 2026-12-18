/*
 * Editing of one console command line, byte by byte (LR5). The USART2 interrupt
 * feeds it every received byte and posts the line to the Console AO once it is
 * complete. No HAL and no kernel here, so the host tests run it as it is.
 *
 * Same rules as the console of LR3 and LR4: printable ASCII is kept, backspace
 * (8) and DEL (127) erase, other control bytes are ignored, CR or LF ends the
 * line and the LF of a CR LF pair is skipped. A line longer than the buffer is
 * marked too long; erasing it back to a fitting length clears the mark.
 */
#ifndef PLATFORM_LINE_EDIT_H
#define PLATFORM_LINE_EDIT_H

#include <stdbool.h>
#include <stdint.h>

/* Buffer with the terminating NUL: 31 characters, as in LR3 and LR4. */
#define LINE_EDIT_MAX 32U

typedef struct {
    char text[LINE_EDIT_MAX]; /* NUL-terminated once a line is complete */
    uint8_t len;              /* characters kept in text */
    uint16_t excess;          /* characters typed past the buffer */
} line_edit_t;

/* An empty line. */
void line_edit_clear(line_edit_t *ed);

/* Takes one received byte. True when it ended a line: text then holds the line
 * (or its start, see line_edit_too_long) until line_edit_clear(). */
bool line_edit_put(line_edit_t *ed, uint8_t c);

/* The completed line did not fit: running its start would do something else. */
bool line_edit_too_long(const line_edit_t *ed);

#endif /* PLATFORM_LINE_EDIT_H */
