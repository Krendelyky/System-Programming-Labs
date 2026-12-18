/*
 * Line editing of the console (LR5): the USART2 interrupt feeds every byte to
 * Platform/line_edit.c and posts the line it completes. Same rules as the
 * byte-by-byte editing of the console in LR3 and LR4.
 */
#include <string.h>

#include "line_edit.h"
#include "unity.h"

static line_edit_t ed;
static char lines[8][LINE_EDIT_MAX];
static bool too_long[8];
static unsigned count;

/* Feeds text and keeps every line it completes, as the interrupt would post them. */
static void type(const char *text)
{
    for (const char *p = text; *p != '\0'; p++) {
        if (line_edit_put(&ed, (uint8_t)*p)) {
            TEST_ASSERT_LESS_THAN_UINT(8, count);
            strcpy(lines[count], ed.text);
            too_long[count] = line_edit_too_long(&ed);
            count++;
            line_edit_clear(&ed);
        }
    }
}

void setUp(void)
{
    line_edit_clear(&ed);
    memset(lines, 0, sizeof lines);
    memset(too_long, 0, sizeof too_long);
    count = 0;
}

void tearDown(void) {}

/* CR LF ends one line; backspace edits before Enter. */
static void test_backspace_and_cr_lf(void)
{
    type("uarx\bt\r\n");
    TEST_ASSERT_EQUAL_UINT(1, count);
    TEST_ASSERT_EQUAL_STRING("uart", lines[0]);
    TEST_ASSERT_FALSE(too_long[0]);
}

/* CR alone and LF alone both end a line; an empty CR line is still a line. */
static void test_line_ends(void)
{
    type("arm\rdisarm\n\r");
    TEST_ASSERT_EQUAL_UINT(3, count);
    TEST_ASSERT_EQUAL_STRING("arm", lines[0]);
    TEST_ASSERT_EQUAL_STRING("disarm", lines[1]);
    TEST_ASSERT_EQUAL_STRING("", lines[2]);
}

/* Control bytes are dropped, DEL erases like backspace. */
static void test_control_bytes(void)
{
    type("\x01mem\x7fm\x1b\r");
    TEST_ASSERT_EQUAL_UINT(1, count);
    TEST_ASSERT_EQUAL_STRING("mem", lines[0]);
}

/* 31 characters fit; a longer line is marked and must not be run. */
static void test_too_long(void)
{
    type("0123456789012345678901234567890\r");
    TEST_ASSERT_EQUAL_STRING("0123456789012345678901234567890", lines[0]);
    TEST_ASSERT_FALSE(too_long[0]);

    type("0123456789012345678901234567890123456789\r");
    TEST_ASSERT_EQUAL_UINT(2, count);
    TEST_ASSERT_TRUE(too_long[1]);
}

/* Erased back to a fitting length, a long line runs again. */
static void test_erase_back_to_fit(void)
{
    type("uart                             "); /* 33 characters */
    for (int i = 0; i < 29; i++) {
        type("\b");
    }
    type("\r");
    TEST_ASSERT_EQUAL_UINT(1, count);
    TEST_ASSERT_FALSE(too_long[0]);
    TEST_ASSERT_EQUAL_STRING("uart", lines[0]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_backspace_and_cr_lf);
    RUN_TEST(test_line_ends);
    RUN_TEST(test_control_bytes);
    RUN_TEST(test_too_long);
    RUN_TEST(test_erase_back_to_fit);
    return UNITY_END();
}
