/* keys.h - the parts of the terminal layer that need no terminal: turning
 * input bytes into Key events, and guessing the colour depth from the
 * environment. Pure code, shared by term_win.c, term_posix.c and the tests. */
#ifndef CLUDO_KEYS_H
#define CLUDO_KEYS_H

#include <stdint.h>

#include "term.h"

/* Incremental decoder. A zeroed struct is ready to use. */
typedef struct {
    uint8_t state;
    uint8_t len;            /* bytes collected in buf                      */
    uint8_t need;           /* UTF-8 or legacy mouse bytes still to come   */
    unsigned char buf[32];  /* parameters, or the start of a character     */
} KeyDecoder;

/* Feed one byte. Returns 1 and fills k when it completes an event. */
int keys_feed(KeyDecoder *d, unsigned char byte, Key *k);

/* How many ms of silence end the sequence being collected, or 0 when nothing
 * is pending that time could decide. */
int keys_patience(const KeyDecoder *d);

/* Call after that silence: a lone Esc becomes KEY_ESC (returns 1), an
 * unfinished sequence is dropped (returns 0). */
int keys_expire(KeyDecoder *d, Key *k);

/* Meaning of a C0 control character or DEL; KEY_NONE if it has none here. */
KeyType keys_control(uint32_t ch);

/* Nonzero if a code point may be reported as KEY_CHAR. */
int keys_printable(uint32_t cp);

/* Looks up an environment variable; getenv fits. */
typedef char *(*EnvFn)(const char *name);

/* CLUDO_COLOR and NO_COLOR: returns 1 and sets out if the user decided. */
int keys_depth_override(EnvFn env, ColorDepth *out);

/* Best guess from COLORTERM, WT_SESSION, TERM_PROGRAM and TERM. */
ColorDepth keys_depth_guess(EnvFn env);

#endif
