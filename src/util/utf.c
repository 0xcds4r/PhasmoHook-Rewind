#include "phasmohook/utf.h"

size_t pha_utf16_to_utf8(const uint16_t *units, uint32_t count, char *out, size_t capacity) {
    if (out == NULL || capacity == 0) {
        return 0;
    }
    out[0] = 0;
    if (units == NULL) {
        return 0;
    }
    size_t written = 0;
    for (uint32_t i = 0; i < count && written + 4 < capacity; ++i) {
        uint32_t codepoint = units[i];
        if (codepoint >= 0xD800 && codepoint <= 0xDBFF && i + 1 < count && units[i + 1] >= 0xDC00 &&
            units[i + 1] <= 0xDFFF) {
            codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (units[i + 1] - 0xDC00);
            ++i;
        }
        if (codepoint < 0x20) {
            out[written++] = ' ';
        } else if (codepoint < 0x80) {
            out[written++] = (char)codepoint;
        } else if (codepoint < 0x800) {
            out[written++] = (char)(0xC0 | (codepoint >> 6));
            out[written++] = (char)(0x80 | (codepoint & 0x3F));
        } else if (codepoint < 0x10000) {
            out[written++] = (char)(0xE0 | (codepoint >> 12));
            out[written++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
            out[written++] = (char)(0x80 | (codepoint & 0x3F));
        } else {
            out[written++] = (char)(0xF0 | (codepoint >> 18));
            out[written++] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
            out[written++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
            out[written++] = (char)(0x80 | (codepoint & 0x3F));
        }
    }
    out[written] = 0;
    return written;
}

uint32_t pha_utf8_next(const char **text) {
    const unsigned char *s = (const unsigned char *)*text;
    if (s == NULL || *s == 0) {
        return 0;
    }
    if (s[0] < 0x80) {
        *text += 1;
        return s[0];
    }
    uint32_t value;
    int extra;
    if ((s[0] & 0xE0) == 0xC0) {
        value = s[0] & 0x1F;
        extra = 1;
    } else if ((s[0] & 0xF0) == 0xE0) {
        value = s[0] & 0x0F;
        extra = 2;
    } else if ((s[0] & 0xF8) == 0xF0) {
        value = s[0] & 0x07;
        extra = 3;
    } else {
        *text += 1;
        return 0xFFFD;
    }
    for (int i = 1; i <= extra; ++i) {
        if (s[i] == 0 || (s[i] & 0xC0) != 0x80) {
            *text += i;
            return 0xFFFD;
        }
        value = (value << 6) | (uint32_t)(s[i] & 0x3F);
    }
    *text += extra + 1;
    return value;
}
