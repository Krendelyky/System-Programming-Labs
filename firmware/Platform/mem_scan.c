#include "mem_scan.h"

void mem_paint(uint32_t *lo, size_t words, uint32_t pattern)
{
    /* volatile: the compiler must not drop stores to RAM it thinks is unused. */
    volatile uint32_t *p = lo;
    for (size_t i = 0; i < words; i++) {
        p[i] = pattern;
    }
}

size_t mem_untouched_words(const uint32_t *lo, size_t words, uint32_t pattern)
{
    const volatile uint32_t *p = lo;
    size_t n = 0;
    while (n < words && p[n] == pattern) {
        n++;
    }
    return n;
}
