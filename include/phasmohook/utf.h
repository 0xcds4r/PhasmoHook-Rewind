// UTF-16 (il2cpp strings) and UTF-8 helpers.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Converts UTF-16 code units into UTF-8, surrogate pairs included. Returns the
// number of bytes written (always NUL terminated when capacity > 0).
size_t pha_utf16_to_utf8(const uint16_t *units, uint32_t count, char *out, size_t capacity);

// Decodes one UTF-8 codepoint and advances *text. Returns 0 at the end.
uint32_t pha_utf8_next(const char **text);
