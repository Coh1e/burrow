#ifndef BRW_LITERAL_H
#define BRW_LITERAL_H

#include <stdio.h>

/* Visit non-overlapping byte offsets in a borrowed, NUL-terminated string.
   needle must be nonempty. A NULL visitor counts without reporting offsets. */
typedef void (*brw_literal_match)(size_t offset, void *context);
size_t brw_literal_scan(const char *text, const char *needle, brw_literal_match visit, void *context);

/* All strings are borrowed and NUL-terminated. A NULL replacement prints
   byte offsets; otherwise write the replaced text. Return zero on success
   or nonzero on invalid input, count mismatch, or write failure. The caller
   owns output and discards it on error. A NULL expected count requires at
   least one match. */
int brw_literal(FILE *output, const char *text, const char *needle,
                const char *replacement, const size_t *expected);
#endif
