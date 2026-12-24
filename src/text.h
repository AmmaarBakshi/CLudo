/* text.h - UTF-8 helpers and cleaning of untrusted text. */
#ifndef CLUDO_TEXT_H
#define CLUDO_TEXT_H

#include <stddef.h>
#include <stdint.h>

/* Decode one code point at *s and advance it. Malformed bytes yield U+FFFD
 * and advance by one. Returns 0 at the end of the string. */
uint32_t utf8_next(const char **s);

/* Encode cp into out (needs 4 bytes). Returns the byte count. */
int utf8_encode(uint32_t cp, char *out);

/* Terminal columns used by a code point: 0 (combining), 1 or 2. */
int cp_width(uint32_t cp);

/* Terminal columns used by a string. */
int text_width(const char *s);

/* Copy src into dst keeping only printable, single-column characters, so
 * names and chat from other machines can never inject escape sequences or
 * break the layout. Trims outer spaces, collapses runs of spaces and never
 * splits a character. Returns the byte length written. */
size_t text_clean(char *dst, size_t cap, const char *src);

/* snprintf-like bounded copy; always terminates. */
void text_copy(char *dst, size_t cap, const char *src);

#endif
