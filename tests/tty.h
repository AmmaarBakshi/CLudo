/* tty.h - drive a full-screen terminal program from a test.
 *
 * tty_start() runs a program inside a real pseudo terminal (ConPTY on
 * Windows, posix_openpt elsewhere) and keeps a copy of what a user would see
 * by interpreting everything the program prints. Tests type keys, wait for
 * text to appear and look at the screen:
 *
 *     #include "tty.c"      // first, before any system header
 *     #include "check.h"
 *
 *     const char *argv[] = {"./cludo", NULL};
 *     const char *env[] = {"CLUDO_HOME=/tmp/some-dir", NULL};
 *     Tty *t = tty_start(argv, env, 100, 32);
 *     CHECK(tty_wait_text(t, "New game", 3000));
 *     tty_send(t, TTY_DOWN TTY_ENTER);
 *     tty_click_text(t, "Start");
 *     tty_send(t, "q");
 *     CHECK_INT(tty_wait_exit(t, 2000), 0);
 *     tty_close(t);
 *
 * Several terminals can be open at once, for example a LAN host and a client.
 * Output is only read inside the functions that wait (tty_pump, tty_wait_*),
 * so keep calling one of them while a program runs. Include tty.c rather than
 * linking it: the Makefile builds every test from a single file. It needs
 * plat.c and text.c. All functions accept a NULL Tty and then report failure,
 * so a test needs no special case when tty_start() fails.
 */
#ifndef CLUDO_TTY_H
#define CLUDO_TTY_H

#include <stddef.h>
#include <stdint.h>

/* Keys, as a terminal sends them. A lone Esc followed at once by other bytes
 * reads as Alt+key, so tty_pump() for about 100 ms after TTY_ESC. */
#define TTY_ENTER     "\r"
#define TTY_ESC       "\x1b"
#define TTY_TAB       "\t"
#define TTY_BACKTAB   "\x1b[Z"
#define TTY_BACKSPACE "\x7f"
#define TTY_DELETE    "\x1b[3~"
#define TTY_UP        "\x1b[A"
#define TTY_DOWN      "\x1b[B"
#define TTY_RIGHT     "\x1b[C"
#define TTY_LEFT      "\x1b[D"
#define TTY_HOME      "\x1b[H"
#define TTY_END       "\x1b[F"
#define TTY_PGUP      "\x1b[5~"
#define TTY_PGDN      "\x1b[6~"
#define TTY_CTRL_C    "\x03"

typedef struct Tty Tty;

/* Colours are always resolved to 0xRRGGBB, whatever the program used. */
enum { TTY_BOLD = 1, TTY_DIM = 2, TTY_UNDERLINE = 4 };
typedef struct {
    uint32_t ch;     /* 0 = right half of a double-width character */
    uint32_t fg, bg;
    uint8_t attr;
} TtyCell;

/* Start argv[0] with a w x h terminal. env lists changes to the inherited
 * environment, ended by NULL: "NAME=value" sets, "NAME" alone removes. By
 * default TERM=xterm-256color, COLORTERM=truecolor, and NO_COLOR and
 * CLUDO_COLOR are removed. env may be NULL. Returns NULL (after printing the
 * reason to stderr) if the program or the terminal cannot be started. */
Tty *tty_start(const char *const argv[], const char *const env[], int w,
               int h);

/* Kill the program if it still runs, and free everything. */
void tty_close(Tty *t);

void tty_send(Tty *t, const char *keys);
void tty_send_bytes(Tty *t, const char *bytes, size_t len);

/* Mouse, at 0-based cells. tty_click_text clicks the middle of the first
 * occurrence of a text and returns 0 when it is not on the screen. */
void tty_click(Tty *t, int x, int y);
void tty_hover(Tty *t, int x, int y);
void tty_wheel(Tty *t, int x, int y, int up);
int tty_click_text(Tty *t, const char *text);

/* Process output for ms milliseconds. Returns 0 (possibly early) once the
 * program has ended and all of its output was read, otherwise 1. */
int tty_pump(Tty *t, int ms);

/* Process output until the condition holds: a row contains the text, no row
 * contains it, or nothing was printed for quiet_ms (which never happens while
 * something is animated). Returns 1, or 0 when ms passed or the program ended
 * first. Frames between ESC[?2026h and ESC[?2026l are only looked at when
 * complete. */
int tty_wait_text(Tty *t, const char *text, int ms);
int tty_wait_gone(Tty *t, const char *text, int ms);
int tty_wait_quiet(Tty *t, int quiet_ms, int ms);

/* Wait for the program to end. Returns its exit code, or -1 on timeout. */
int tty_wait_exit(Tty *t, int ms);

/* Exit code, 128 + signal number if a signal ended it (POSIX), or -1 while
 * it is running. */
int tty_exit_code(Tty *t);

void tty_resize(Tty *t, int w, int h);

/* ---- looking at the screen -------------------------------------------- */

int tty_width(const Tty *t);
int tty_height(const Tty *t);

/* Row y as UTF-8 without trailing spaces. Valid until the next call for the
 * same terminal; "" outside the screen. */
const char *tty_line(Tty *t, int y);

/* First occurrence of text within one row, scanning from the top. */
int tty_find(Tty *t, const char *text, int *x, int *y);

const TtyCell *tty_cell(const Tty *t, int x, int y); /* NULL if outside */

/* The whole screen as malloc'd text (caller frees), one line per row. With
 * colour every character is preceded by its own complete sequence
 *     ESC [ 0 (;1 bold) (;2 dim) (;4 underline) ;38;2;r;g;b;48;2;r;g;b m
 * and every row ends with ESC [ 0 m. Without colour rows are trimmed. */
char *tty_dump(Tty *t, int with_color);

int tty_cursor(const Tty *t, int *x, int *y); /* returns 1 if visible */
int tty_alt_screen(const Tty *t);             /* 1 = full-screen mode */
const char *tty_title(const Tty *t);          /* last window title    */
int tty_bells(const Tty *t);                  /* BEL characters so far */

#endif
