#ifndef CORDLESS_UTIL_CLIPBOARD_H
#define CORDLESS_UTIL_CLIPBOARD_H

// RAM-only app copy, with best-effort system clipboard copy.
#include <stdint.h>
int clipboard_set_utf8(const char *utf8);
void clipboard_clear_local(void);
int clipboard_has_local(void);
int clipboard_insert_local(uint16_t *text,int len,int caret,int limit,int *new_caret);

#endif  // CORDLESS_UTIL_CLIPBOARD_H
