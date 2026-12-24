/* term.h - raw terminal access: keyboard, mouse, size and output.
 * Implemented by term_win.c (Windows console) and term_posix.c (termios). */
#ifndef CLUDO_TERM_H
#define CLUDO_TERM_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    KEY_NONE,
    KEY_CHAR,      /* ch holds the code point (letters, digits, space...)  */
    KEY_ENTER, KEY_ESC, KEY_TAB, KEY_BACKTAB, KEY_BACKSPACE, KEY_DELETE,
    KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
    KEY_HOME, KEY_END, KEY_PGUP, KEY_PGDN,
    KEY_CLICK,     /* left button pressed at x, y                          */
    KEY_HOVER,     /* mouse moved to x, y (best effort)                    */
    KEY_WHEEL_UP, KEY_WHEEL_DOWN,
    KEY_RESIZE,    /* terminal size changed                                */
    KEY_QUIT       /* Ctrl-C, or the input was closed                      */
} KeyType;

typedef struct {
    KeyType type;
    uint32_t ch;
    int x, y; /* 0-based cell, mouse events only */
} Key;

typedef enum { DEPTH_MONO, DEPTH_16, DEPTH_256, DEPTH_TRUE } ColorDepth;

/* Enter raw mode and the alternate screen, hide the cursor, enable UTF-8 and
 * mouse reporting. The terminal is restored on exit, on fatal signals and on
 * Ctrl-Break / window close. Returns 0, or -1 when stdin/stdout is not a
 * usable terminal. */
int term_init(void);
void term_restore(void); /* safe to call more than once */

void term_size(int *w, int *h);

/* Wait up to timeout_ms (0 = just poll) for one event. Returns 1 and fills k,
 * or 0 on timeout. A lone Esc must be told apart from an escape sequence. */
int term_read_key(Key *k, int timeout_ms);

/* Write bytes to the terminal, handling partial writes. */
void term_write(const char *s, size_t len);

/* Best guess from NO_COLOR, COLORTERM, TERM, WT_SESSION and the console. */
ColorDepth term_color_depth(void);

void term_bell(void);
void term_title(const char *title);

#endif
