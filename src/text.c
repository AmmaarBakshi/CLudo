/* text.c - UTF-8 helpers and cleaning of untrusted text. */
#include <string.h>

#include "text.h"
#include "widths.h"

uint32_t utf8_next(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t cp, min;
    int extra, i;

    if (!p[0])
        return 0;
    if (p[0] < 0x80) {
        *s += 1;
        return p[0];
    }
    if ((p[0] & 0xE0) == 0xC0) {
        cp = p[0] & 0x1Fu; extra = 1; min = 0x80;
    } else if ((p[0] & 0xF0) == 0xE0) {
        cp = p[0] & 0x0Fu; extra = 2; min = 0x800;
    } else if ((p[0] & 0xF8) == 0xF0) {
        cp = p[0] & 0x07u; extra = 3; min = 0x10000;
    } else {
        *s += 1;
        return 0xFFFD;
    }
    for (i = 1; i <= extra; i++) {
        if ((p[i] & 0xC0) != 0x80) { /* also stops at the terminator */
            *s += 1;
            return 0xFFFD;
        }
        cp = (cp << 6) | (p[i] & 0x3Fu);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        *s += 1;
        return 0xFFFD;
    }
    *s += extra + 1;
    return cp;
}

int utf8_encode(uint32_t cp, char *out)
{
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        cp = 0xFFFD;
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static int in_table(uint32_t cp, const WidthRange *r, size_t count)
{
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cp > r[mid].hi)
            lo = mid + 1;
        else if (cp < r[mid].lo)
            hi = mid;
        else
            return 1;
    }
    return 0;
}

int cp_width(uint32_t cp)
{
    if (cp < 0x300)
        return 1;
    if (in_table(cp, zero_columns, sizeof zero_columns / sizeof *zero_columns))
        return 0;
    return in_table(cp, two_columns, sizeof two_columns / sizeof *two_columns)
               ? 2 : 1;
}

int text_width(const char *s)
{
    int w = 0;
    uint32_t cp;
    while ((cp = utf8_next(&s)) != 0)
        w += cp_width(cp);
    return w;
}

size_t text_clean(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    int space = 0;
    uint32_t cp;

    if (!cap)
        return 0;
    while ((cp = utf8_next(&src)) != 0) {
        char enc[4];
        int len;
        if (cp == ' ' || cp == '\t' || cp == 0xA0) {
            space = n > 0;
            continue;
        }
        if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0) || cp == 0xAD ||
            cp == 0xFFFD || (cp >= 0x2028 && cp <= 0x2029) ||
            (cp >= 0xE000 && cp <= 0xF8FF) || (cp & 0xFFFE) == 0xFFFE ||
            cp_width(cp) != 1)
            continue;
        len = utf8_encode(cp, enc);
        if (n + (size_t)len + (size_t)space >= cap)
            break;
        if (space)
            dst[n++] = ' ';
        space = 0;
        memcpy(dst + n, enc, (size_t)len);
        n += (size_t)len;
    }
    dst[n] = '\0';
    return n;
}

void text_copy(char *dst, size_t cap, const char *src)
{
    size_t n;
    if (!cap)
        return;
    n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}
