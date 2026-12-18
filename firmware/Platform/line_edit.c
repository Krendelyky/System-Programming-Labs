#include "line_edit.h"

void line_edit_clear(line_edit_t *ed)
{
    ed->text[0] = '\0';
    ed->len = 0U;
    ed->excess = 0U;
}

bool line_edit_put(line_edit_t *ed, uint8_t c)
{
    if (c == '\r' || c == '\n') {
        if (ed->len == 0U && ed->excess == 0U && c == '\n') {
            return false; /* second half of CR LF */
        }
        ed->text[ed->len] = '\0';
        return true;
    }
    if (c == 8U || c == 127U) {
        if (ed->excess != 0U) {
            ed->excess--;
        } else if (ed->len > 0U) {
            ed->len--;
        }
    } else if (c >= 32U && c < 127U) {
        if (ed->len < LINE_EDIT_MAX - 1U) {
            ed->text[ed->len++] = (char)c;
        } else if (ed->excess < UINT16_MAX) {
            ed->excess++;
        }
    }
    return false;
}

bool line_edit_too_long(const line_edit_t *ed)
{
    return ed->excess != 0U;
}
