/*
 * Stack painting (LR3, MEM command): at boot the free RAM below the stack is
 * filled with a pattern; later the words the stack never reached still hold it.
 * HAL-free, so the host tests run the scan on an ordinary array.
 */
#ifndef PLATFORM_MEM_SCAN_H
#define PLATFORM_MEM_SCAN_H

#include <stddef.h>
#include <stdint.h>

/* Fills words 32-bit words from lo upwards with pattern. */
void mem_paint(uint32_t *lo, size_t words, uint32_t pattern);

/* Number of words from lo upwards that still hold pattern, up to the first
 * changed word. The stack grows down, so everything above that word was used. */
size_t mem_untouched_words(const uint32_t *lo, size_t words, uint32_t pattern);

#endif /* PLATFORM_MEM_SCAN_H */
