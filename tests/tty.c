/* tty.c - pseudo terminal and screen emulator for tests. See tty.h. */
#ifndef _WIN32
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tty.h"
#include "../src/plat.h"
#include "../src/text.h"

#define TTY_FG 0xCCCCCCu /* colours of a program that sets none */
#define TTY_BG 0x0C0C0Cu
#define TTY_PARAMS 32
#define TTY_SLICE_MS 20  /* how often to look whether the program ended */
#define TTY_DRAIN_MS 120 /* silence that means all output has arrived */

typedef struct {
    int x, y;
    TtyCell pen; /* colours and attributes for the next character */
    int inverse;
} TtyCursor;

struct Tty {
    /* the emulated screen */
    int w, h;
    TtyCell *cells;      /* the visible one of the two screens  */
    TtyCell *other;      /* the hidden one                      */
    int alt;             /* cells is the alternate screen       */
    TtyCursor cur, saved;
    int wrap_next;       /* the last column was just written    */
    int autowrap, visible;
    int top, bottom;     /* scrolling region, inclusive         */
    int syncing;         /* between ?2026h and ?2026l           */
    int bells;
    uint32_t last_ch;    /* for CSI b                           */
    char title[256];
    char *row;           /* result of tty_line()                */

    /* the output parser */
    int state;
    int param[TTY_PARAMS];
    unsigned char sub[TTY_PARAMS]; /* parameter was joined with ':' */
    int params;
    char marker;         /* '?', '>'... after CSI               */
    int intermediate;
    char str[256];       /* text of an OSC sequence             */
    size_t str_len;
    unsigned char utf8[5];
    int utf8_len, utf8_need;

    /* the program */
    int exited, exit_code;
    int eof;             /* the output was closed               */
    uint64_t last_output;
#ifdef _WIN32
    HANDLE process, job, in, out, reader, ready;
    void *console;       /* HPCON */
    CRITICAL_SECTION lock;
    char *pending;       /* read by the thread, not yet emulated */
    size_t pending_len, pending_cap;
    int pending_eof;
#else
    pid_t pid;
    int fd;
#endif
};

/* ---- screen ----------------------------------------------------------- */

static int tty_clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static TtyCell *tty_at(const Tty *t, int x, int y)
{
    return &t->cells[(size_t)y * (size_t)t->w + (size_t)x];
}

static void tty_reset_pen(TtyCursor *c)
{
    c->pen.ch = ' ';
    c->pen.fg = TTY_FG;
    c->pen.bg = TTY_BG;
    c->pen.attr = 0;
    c->inverse = 0;
}

/* Blank cells from (x, y) on, in the current background colour. */
static void tty_blank(Tty *t, int x, int y, int count)
{
    TtyCell cell, *p = tty_at(t, x, y);
    cell.ch = ' ';
    cell.fg = t->cur.pen.fg;
    cell.bg = t->cur.pen.bg;
    cell.attr = 0;
    while (count-- > 0)
        *p++ = cell;
}

static void tty_scroll(Tty *t, int top, int bottom, int lines, int up)
{
    int rows = bottom - top + 1, keep;
    size_t row = (size_t)t->w * sizeof(TtyCell);

    lines = tty_clamp(lines, 0, rows);
    keep = rows - lines;
    if (up) {
        memmove(tty_at(t, 0, top), tty_at(t, 0, top + lines),
                (size_t)keep * row);
        tty_blank(t, 0, top + keep, lines * t->w);
    } else {
        memmove(tty_at(t, 0, top + lines), tty_at(t, 0, top),
                (size_t)keep * row);
        tty_blank(t, 0, top, lines * t->w);
    }
}

static void tty_move(Tty *t, int x, int y)
{
    t->cur.x = tty_clamp(x, 0, t->w - 1);
    t->cur.y = tty_clamp(y, 0, t->h - 1);
    t->wrap_next = 0;
}

static void tty_line_feed(Tty *t)
{
    t->wrap_next = 0;
    if (t->cur.y == t->bottom)
        tty_scroll(t, t->top, t->bottom, 1, 1);
    else if (t->cur.y < t->h - 1)
        t->cur.y++;
}

static void tty_print(Tty *t, uint32_t ch)
{
    int width = cp_width(ch);
    TtyCell cell = t->cur.pen, *p;

    if (width == 0 || width > t->w)
        return;
    if (t->wrap_next && t->autowrap) {
        t->cur.x = 0;
        tty_line_feed(t);
    }
    if (t->cur.x + width > t->w)
        t->cur.x = t->w - width;
    if (t->cur.inverse) {
        cell.fg = t->cur.pen.bg;
        cell.bg = t->cur.pen.fg;
    }
    cell.ch = ch;
    p = tty_at(t, t->cur.x, t->cur.y);
    *p = cell;
    if (width == 2) {
        p[1] = cell;
        p[1].ch = 0;
    }
    t->last_ch = ch;
    t->cur.x += width;
    t->wrap_next = t->cur.x >= t->w;
    if (t->wrap_next)
        t->cur.x = t->w - 1;
}

static void tty_use_alt(Tty *t, int alt)
{
    TtyCell *swap = t->cells;
    if (t->alt == alt)
        return;
    t->alt = alt;
    t->cells = t->other;
    t->other = swap;
    if (alt)
        tty_blank(t, 0, 0, t->w * t->h);
}

static TtyCell *tty_new_cells(int w, int h)
{
    size_t i, n = (size_t)w * (size_t)h;
    TtyCell *cells = malloc(n * sizeof *cells);
    for (i = 0; cells && i < n; i++) {
        cells[i].ch = ' ';
        cells[i].fg = TTY_FG;
        cells[i].bg = TTY_BG;
        cells[i].attr = 0;
    }
    return cells;
}

/* Copy what fits of an old screen into a new one of another size. */
static TtyCell *tty_resized(const TtyCell *old, int ow, int oh, int w, int h)
{
    TtyCell *cells = tty_new_cells(w, h);
    int y, copy_w = ow < w ? ow : w;
    for (y = 0; cells && y < h && y < oh; y++)
        memcpy(cells + (size_t)y * (size_t)w, old + (size_t)y * (size_t)ow,
               (size_t)copy_w * sizeof *cells);
    return cells;
}

/* Returns 0, or -1 when out of memory (the screen then keeps its size). */
static int tty_set_size(Tty *t, int w, int h)
{
    TtyCell *a = tty_resized(t->cells, t->w, t->h, w, h);
    TtyCell *b = tty_resized(t->other, t->w, t->h, w, h);
    char *row = malloc((size_t)w * 4 + 1);
    if (!a || !b || !row) {
        free(a);
        free(b);
        free(row);
        return -1;
    }
    free(t->cells);
    free(t->other);
    free(t->row);
    t->cells = a;
    t->other = b;
    t->row = row;
    row[0] = '\0';
    t->w = w;
    t->h = h;
    t->top = 0;
    t->bottom = h - 1;
    tty_move(t, t->cur.x, t->cur.y);
    return 0;
}

static Tty *tty_new(int w, int h)
{
    Tty *t = calloc(1, sizeof *t);
    if (!t || w < 1 || h < 1) {
        free(t);
        return NULL;
    }
    tty_reset_pen(&t->cur);
    t->saved = t->cur;
    t->autowrap = t->visible = 1;
    t->exit_code = -1;
#ifndef _WIN32
    t->fd = -1;
#endif
    if (tty_set_size(t, w, h) != 0) {
        free(t);
        return NULL;
    }
    return t;
}

static void tty_free(Tty *t)
{
    free(t->cells);
    free(t->other);
    free(t->row);
    free(t);
}

/* ---- escape sequences ------------------------------------------------- */

enum { VT_TEXT, VT_ESC, VT_ESC_ARG, VT_CSI, VT_OSC, VT_STRING, VT_STRING_ESC };

/* The xterm palette: 16 named colours, a 6x6x6 cube and 24 greys. */
static uint32_t tty_palette(int i)
{
    static const uint32_t base[16] = {
        0x0C0C0C, 0xC50F1F, 0x13A10E, 0xC19C00, 0x0037DA, 0x881798, 0x3A96DD,
        0xCCCCCC, 0x767676, 0xE74856, 0x16C60C, 0xF9F1A5, 0x3B78FF, 0xB4009E,
        0x61D6D6, 0xF2F2F2
    };
    static const uint32_t level[6] = {0, 95, 135, 175, 215, 255};
    uint32_t grey;

    i = tty_clamp(i, 0, 255);
    if (i < 16)
        return base[i];
    if (i < 232) {
        i -= 16;
        return level[i / 36] << 16 | level[i / 6 % 6] << 8 | level[i % 6];
    }
    grey = (uint32_t)(8 + (i - 232) * 10);
    return grey << 16 | grey << 8 | grey;
}

/* The colour after a 38 or 48 at *i: "5;n", "2;r;g;b" or "2::r:g:b". */
static void tty_extended_color(const Tty *t, int *i, uint32_t *color)
{
    int kind = *i + 1 < t->params ? t->param[*i + 1] : 0;
    int at = *i + 2;

    if (kind == 5 && at < t->params) {
        *color = tty_palette(t->param[at]);
        *i = at;
    } else if (kind == 2) {
        /* With colons there may be a colour space before the red value. */
        if (at + 3 < t->params && t->sub[at] && t->sub[at + 3])
            at++;
        if (at + 2 < t->params)
            *color = (uint32_t)tty_clamp(t->param[at], 0, 255) << 16 |
                     (uint32_t)tty_clamp(t->param[at + 1], 0, 255) << 8 |
                     (uint32_t)tty_clamp(t->param[at + 2], 0, 255);
        *i = at + 2;
    }
}

static void tty_sgr(Tty *t)
{
    TtyCell *pen = &t->cur.pen;
    int i;

    for (i = 0; i < t->params; i++) {
        int p = t->param[i];
        if (p == 0)
            tty_reset_pen(&t->cur);
        else if (p == 1)
            pen->attr |= TTY_BOLD;
        else if (p == 2)
            pen->attr |= TTY_DIM;
        else if (p == 4 || p == 21)
            pen->attr |= TTY_UNDERLINE;
        else if (p == 22)
            pen->attr &= (uint8_t)~(TTY_BOLD | TTY_DIM);
        else if (p == 24)
            pen->attr &= (uint8_t)~TTY_UNDERLINE;
        else if (p == 7)
            t->cur.inverse = 1;
        else if (p == 27)
            t->cur.inverse = 0;
        else if (p >= 30 && p <= 37)
            pen->fg = tty_palette(p - 30);
        else if (p >= 40 && p <= 47)
            pen->bg = tty_palette(p - 40);
        else if (p >= 90 && p <= 97)
            pen->fg = tty_palette(p - 90 + 8);
        else if (p >= 100 && p <= 107)
            pen->bg = tty_palette(p - 100 + 8);
        else if (p == 39)
            pen->fg = TTY_FG;
        else if (p == 49)
            pen->bg = TTY_BG;
        else if (p == 38)
            tty_extended_color(t, &i, &pen->fg);
        else if (p == 48)
            tty_extended_color(t, &i, &pen->bg);
        while (i + 1 < t->params && t->sub[i + 1])
            i++; /* details such as the 3 in "4:3" */
    }
}

static void tty_private_mode(Tty *t, int mode, int on)
{
    switch (mode) {
    case 7: t->autowrap = on; break;
    case 25: t->visible = on; break;
    case 47: case 1047: tty_use_alt(t, on); break;
    case 1049:
        if (on)
            t->saved = t->cur;
        tty_use_alt(t, on);
        if (!on) {
            t->cur = t->saved;
            tty_move(t, t->cur.x, t->cur.y);
        }
        break;
    case 2026: t->syncing = on; break;
    default: break;
    }
}

/* Answer the questions a terminal is expected to answer. ConPTY asks them
 * too and holds back the program until it hears something. */
static void tty_report(Tty *t, int kind)
{
    char s[32];
    if (kind == 'c')
        snprintf(s, sizeof s, "\x1b[?62;22c");
    else if (kind == 5)
        snprintf(s, sizeof s, "\x1b[0n");
    else
        snprintf(s, sizeof s, "\x1b[%d;%dR", t->cur.y + 1, t->cur.x + 1);
    tty_send(t, s);
}

/* Erase after (0), before (1) or all around (2) the cursor. Positions count
 * cells from the top left corner; from and end limit the line or screen. */
static void tty_erase(Tty *t, int what, int from, int here, int end)
{
    if (what == 0)
        from = here;
    else if (what == 1)
        end = here + 1;
    if (what <= 2) /* 3 clears the scrollback, which we do not keep */
        tty_blank(t, from % t->w, from / t->w, end - from);
}

/* Shift the rest of the line right (insert) or left (delete). */
static void tty_shift_chars(Tty *t, int n, int insert)
{
    int x = t->cur.x, rest = t->w - x;
    TtyCell *p = tty_at(t, x, t->cur.y);

    n = tty_clamp(n, 0, rest);
    if (insert) {
        memmove(p + n, p, (size_t)(rest - n) * sizeof *p);
        tty_blank(t, x, t->cur.y, n);
    } else {
        memmove(p, p + n, (size_t)(rest - n) * sizeof *p);
        tty_blank(t, t->w - n, t->cur.y, n);
    }
}

static void tty_csi_plain(Tty *t, unsigned char final)
{
    int p0 = t->param[0], n = p0 > 0 ? p0 : 1;
    int p1 = t->params > 1 && t->param[1] > 0 ? t->param[1] : 1;
    int x = t->cur.x, y = t->cur.y;
    int here = y * t->w + x, row = y * t->w;
    int in_region = y >= t->top && y <= t->bottom;

    switch (final) {
    case 'A': tty_move(t, x, y - n); break;
    case 'B': case 'e': tty_move(t, x, y + n); break;
    case 'C': case 'a': tty_move(t, x + n, y); break;
    case 'D': tty_move(t, x - n, y); break;
    case 'E': tty_move(t, 0, y + n); break;
    case 'F': tty_move(t, 0, y - n); break;
    case 'G': case '`': tty_move(t, n - 1, y); break;
    case 'd': tty_move(t, x, n - 1); break;
    case 'H': case 'f': tty_move(t, p1 - 1, n - 1); break;
    case 'J': tty_erase(t, p0, 0, here, t->w * t->h); break;
    case 'K': tty_erase(t, p0, row, here, row + t->w); break;
    case 'X': tty_blank(t, x, y, tty_clamp(n, 0, t->w - x)); break;
    case '@': tty_shift_chars(t, n, 1); break;
    case 'P': tty_shift_chars(t, n, 0); break;
    case 'L': if (in_region) tty_scroll(t, y, t->bottom, n, 0); break;
    case 'M': if (in_region) tty_scroll(t, y, t->bottom, n, 1); break;
    case 'S': tty_scroll(t, t->top, t->bottom, n, 1); break;
    case 'T': tty_scroll(t, t->top, t->bottom, n, 0); break;
    case 'b':
        for (n = tty_clamp(n, 0, t->w * t->h); n > 0 && t->last_ch; n--)
            tty_print(t, t->last_ch);
        break;
    case 'r':
        t->top = tty_clamp(n - 1, 0, t->h - 1);
        t->bottom = t->params > 1 && t->param[1] > 0
                        ? tty_clamp(t->param[1] - 1, 0, t->h - 1)
                        : t->h - 1;
        if (t->top >= t->bottom) {
            t->top = 0;
            t->bottom = t->h - 1;
        }
        tty_move(t, 0, 0);
        break;
    case 's': t->saved = t->cur; break;
    case 'u': t->cur = t->saved; tty_move(t, t->cur.x, t->cur.y); break;
    case 'm': tty_sgr(t); break;
    case 'n': if (p0 == 5 || p0 == 6) tty_report(t, p0); break;
    case 'c': if (p0 == 0) tty_report(t, 'c'); break;
    default: break; /* unknown sequences have no effect */
    }
}

static void tty_csi_final(Tty *t, unsigned char final)
{
    int i;
    t->state = VT_TEXT;
    if (t->intermediate)
        return;
    if (!t->marker) {
        tty_csi_plain(t, final);
    } else if (t->marker == '?' && (final == 'h' || final == 'l')) {
        for (i = 0; i < t->params; i++)
            tty_private_mode(t, t->param[i], final == 'h');
    }
}

static void tty_csi_byte(Tty *t, unsigned char b)
{
    int *p = &t->param[t->params - 1];

    if (b >= '0' && b <= '9') {
        if (*p < 100000)
            *p = *p * 10 + (b - '0');
    } else if (b == ';' || b == ':') {
        if (t->params < TTY_PARAMS) {
            t->param[t->params] = 0;
            t->sub[t->params++] = b == ':';
        }
    } else if (b >= 0x3C && b <= 0x3F) {
        t->marker = (char)b;
    } else if (b >= 0x20 && b <= 0x2F) {
        t->intermediate = b;
    } else if (b >= 0x40 && b <= 0x7E) {
        tty_csi_final(t, b);
    }
}

static void tty_esc_byte(Tty *t, unsigned char b)
{
    t->state = VT_TEXT;
    switch (b) {
    case '[':
        t->state = VT_CSI;
        t->params = 1;
        t->param[0] = 0;
        t->sub[0] = 0;
        t->marker = 0;
        t->intermediate = 0;
        break;
    case ']': t->state = VT_OSC; t->str_len = 0; break;
    case 'P': case 'X': case '^': case '_': t->state = VT_STRING; break;
    case '7': t->saved = t->cur; break;
    case '8': t->cur = t->saved; tty_move(t, t->cur.x, t->cur.y); break;
    case 'D': tty_line_feed(t); break;
    case 'E': t->cur.x = 0; tty_line_feed(t); break;
    case 'M':
        if (t->cur.y == t->top)
            tty_scroll(t, t->top, t->bottom, 1, 0);
        else
            tty_move(t, t->cur.x, t->cur.y - 1);
        break;
    default:
        if (b >= 0x20 && b <= 0x2F)
            t->state = VT_ESC_ARG; /* character set, one more byte */
        break;
    }
}

/* "0;title" and "2;title" name the window. */
static void tty_osc_done(Tty *t)
{
    t->str[t->str_len] = '\0';
    if ((t->str[0] == '0' || t->str[0] == '2') && t->str[1] == ';')
        text_copy(t->title, sizeof t->title, t->str + 2);
}

static void tty_control(Tty *t, unsigned char b)
{
    switch (b) {
    case '\a': t->bells++; break;
    case '\b': tty_move(t, t->cur.x - 1, t->cur.y); break;
    case '\t': tty_move(t, (t->cur.x / 8 + 1) * 8, t->cur.y); break;
    case '\n': case '\v': case '\f': tty_line_feed(t); break;
    case '\r': tty_move(t, 0, t->cur.y); break;
    default: break;
    }
}

static void tty_text_byte(Tty *t, unsigned char b)
{
    const char *p = (const char *)t->utf8;

    if (t->utf8_need) {
        if ((b & 0xC0) == 0x80) {
            t->utf8[t->utf8_len++] = b;
            if (--t->utf8_need == 0) {
                t->utf8[t->utf8_len] = '\0';
                tty_print(t, utf8_next(&p));
            }
            return;
        }
        t->utf8_need = 0; /* cut short: b starts something new */
        tty_print(t, 0xFFFD);
    }
    if (b < 0x20) {
        tty_control(t, b);
    } else if (b < 0x7F) {
        tty_print(t, b);
    } else if (b >= 0xC2 && b <= 0xF4) {
        t->utf8[0] = b;
        t->utf8_len = 1;
        t->utf8_need = b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
    } else if (b != 0x7F) {
        tty_print(t, 0xFFFD);
    }
}

static void tty_feed(Tty *t, const char *bytes, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        unsigned char b = (unsigned char)bytes[i];
        int in_string = t->state == VT_OSC || t->state == VT_STRING;

        if (b == 0x1B) {
            if (t->state == VT_OSC)
                tty_osc_done(t);
            t->state = in_string ? VT_STRING_ESC : VT_ESC;
        } else if (in_string) {
            if (b == 0x07) {
                if (t->state == VT_OSC)
                    tty_osc_done(t);
                t->state = VT_TEXT;
            } else if (t->state == VT_OSC && t->str_len + 1 < sizeof t->str) {
                t->str[t->str_len++] = (char)b;
            }
        } else if (t->state == VT_STRING_ESC && b == '\\') {
            t->state = VT_TEXT;
        } else if (t->state == VT_ESC || t->state == VT_STRING_ESC) {
            tty_esc_byte(t, b);
        } else if (t->state == VT_ESC_ARG) {
            t->state = VT_TEXT;
        } else if (t->state == VT_CSI && b >= 0x20) {
            tty_csi_byte(t, b);
        } else {
            tty_text_byte(t, b);
        }
    }
}

/* ---- pseudo terminal: Windows ----------------------------------------- */

#ifdef _WIN32

#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif

/* Looked up at run time: older headers lack them. */
typedef HRESULT (WINAPI *TtyCreateFn)(COORD, HANDLE, HANDLE, DWORD, void **);
typedef HRESULT (WINAPI *TtyResizeFn)(void *, COORD);
typedef void (WINAPI *TtyCloseFn)(void *);
static TtyCreateFn tty_create_console;
static TtyResizeFn tty_resize_console;
static TtyCloseFn tty_close_console;

static int tty_load_api(void)
{
    HMODULE k = GetModuleHandleA("kernel32.dll");
    FARPROC create = GetProcAddress(k, "CreatePseudoConsole");
    FARPROC resize = GetProcAddress(k, "ResizePseudoConsole");
    FARPROC close = GetProcAddress(k, "ClosePseudoConsole");
    if (!create || !resize || !close)
        return -1;
    memcpy(&tty_create_console, &create, sizeof create);
    memcpy(&tty_resize_console, &resize, sizeof resize);
    memcpy(&tty_close_console, &close, sizeof close);
    return 0;
}

static COORD tty_coord(int w, int h)
{
    COORD c;
    c.X = (SHORT)w;
    c.Y = (SHORT)h;
    return c;
}

/* Reads output all the time: the console stops working, and cannot even be
 * closed, while nobody takes its output. */
static DWORD WINAPI tty_reader(void *arg)
{
    Tty *t = arg;
    char buf[8192];
    DWORD n;

    while (ReadFile(t->out, buf, sizeof buf, &n, NULL) && n) {
        EnterCriticalSection(&t->lock);
        if (t->pending_len + n > t->pending_cap) {
            size_t cap = (t->pending_len + n) * 2;
            char *bigger = realloc(t->pending, cap);
            if (bigger) {
                t->pending = bigger;
                t->pending_cap = cap;
            }
        }
        if (t->pending_len + n <= t->pending_cap) {
            memcpy(t->pending + t->pending_len, buf, n);
            t->pending_len += n;
        }
        LeaveCriticalSection(&t->lock);
        SetEvent(t->ready);
    }
    EnterCriticalSection(&t->lock);
    t->pending_eof = 1;
    LeaveCriticalSection(&t->lock);
    SetEvent(t->ready);
    return 0;
}

/* Quote one argument the way the C runtime takes command lines apart. Only
 * where needed: cmd.exe does not recognize a quoted "/c". */
static size_t tty_quote(char *out, const char *arg)
{
    size_t n = 0, slashes = 0;
    if (*arg && !strpbrk(arg, " \t\"")) {
        memcpy(out, arg, strlen(arg));
        return strlen(arg);
    }
    out[n++] = '"';
    for (; *arg; arg++) {
        if (*arg == '"') {
            for (slashes++; slashes; slashes--)
                out[n++] = '\\';
        } else {
            slashes = *arg == '\\' ? slashes + 1 : 0;
        }
        out[n++] = *arg;
    }
    for (; slashes; slashes--)
        out[n++] = '\\';
    out[n++] = '"';
    return n;
}

static char *tty_command_line(const char *const argv[])
{
    size_t cap = 1, n = 0;
    char *line, *p;
    int i;
    for (i = 0; argv[i]; i++)
        cap += strlen(argv[i]) * 2 + 3;
    line = malloc(cap);
    for (i = 0; line && argv[i]; i++) {
        if (i)
            line[n++] = ' ';
        n += tty_quote(line + n, argv[i]);
        /* "./cludo" is only found when written ".\cludo". */
        for (p = line; i == 0 && p < line + n; p++)
            if (*p == '/')
                *p = '\\';
    }
    if (line)
        line[n] = '\0';
    return line;
}

static size_t tty_name_len(const char *entry)
{
    /* Hidden entries such as "=C:=C:\dir" begin with the '='. */
    return *entry ? 1 + strcspn(entry + 1, "=") : 0;
}

/* Does the list mention this variable? */
static int tty_changes(const char *const env[], const char *entry)
{
    size_t n = tty_name_len(entry);
    for (; env && *env; env++)
        if (tty_name_len(*env) == n && _strnicmp(*env, entry, n) == 0)
            return 1;
    return 0;
}

static size_t tty_add_vars(char *out, const char *const env[],
                           const char *const over[])
{
    size_t n = 0;
    for (; env && *env; env++) {
        if (strchr(*env, '=') && !tty_changes(over, *env)) {
            size_t len = strlen(*env) + 1;
            memcpy(out + n, *env, len);
            n += len;
        }
    }
    return n;
}

static const char *const tty_default_env[] = {
    "TERM=xterm-256color", "COLORTERM=truecolor", "NO_COLOR", "CLUDO_COLOR",
    NULL
};

/* The inherited environment with the changes applied, as one block. */
static char *tty_environment(const char *const env[])
{
    char *all = GetEnvironmentStringsA(), *p, *block;
    size_t n = 0, cap = 256;
    const char *const *e;

    if (!all)
        return NULL;
    for (p = all; *p; p += strlen(p) + 1)
        cap += strlen(p) + 1;
    for (e = env; e && *e; e++)
        cap += strlen(*e) + 1;
    block = malloc(cap);
    for (p = all; block && *p; p += strlen(p) + 1) {
        size_t len = strlen(p) + 1;
        if (tty_changes(env, p) || tty_changes(tty_default_env, p))
            continue;
        memcpy(block + n, p, len);
        n += len;
    }
    if (block) {
        n += tty_add_vars(block + n, tty_default_env, env);
        n += tty_add_vars(block + n, env, NULL);
        block[n] = '\0';
    }
    FreeEnvironmentStringsA(all);
    return block;
}

static int tty_open_console(Tty *t)
{
    HANDLE in_read, out_write;
    HRESULT hr;

    if (!CreatePipe(&in_read, &t->in, NULL, 0))
        return -1;
    if (!CreatePipe(&t->out, &out_write, NULL, 0)) {
        CloseHandle(in_read);
        return -1;
    }
    hr = tty_create_console(tty_coord(t->w, t->h), in_read, out_write, 0,
                            &t->console);
    CloseHandle(in_read);
    CloseHandle(out_write);
    if (FAILED(hr))
        return -1;
    t->ready = CreateEventA(NULL, FALSE, FALSE, NULL);
    t->reader = CreateThread(NULL, 0, tty_reader, t, 0, NULL);
    return t->ready && t->reader ? 0 : -1;
}

/* A job takes the program's own children along when it is closed, even if
 * the test itself crashes. */
static void tty_make_job(Tty *t)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
    t->job = CreateJobObjectA(NULL, NULL);
    memset(&info, 0, sizeof info);
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (t->job) {
        SetInformationJobObject(t->job, JobObjectExtendedLimitInformation,
                                &info, sizeof info);
        AssignProcessToJobObject(t->job, t->process);
    }
}

static int tty_run(Tty *t, char *line, char *block)
{
    STARTUPINFOEXA si;
    PROCESS_INFORMATION pi;
    SIZE_T size = 0;
    int ok;

    memset(&si, 0, sizeof si);
    si.StartupInfo.cb = sizeof si;
    /* Without this the program would inherit the redirected output of the
     * test instead of using its new console. */
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    si.lpAttributeList = malloc(size);
    if (!si.lpAttributeList)
        return -1;
    ok = InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
    if (ok) {
        ok = UpdateProcThreadAttribute(
                 si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                 t->console, sizeof t->console, NULL, NULL) &&
             CreateProcessA(NULL, line, NULL, NULL, FALSE,
                            EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED,
                            block, NULL, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    free(si.lpAttributeList);
    if (!ok)
        return -1;
    t->process = pi.hProcess;
    tty_make_job(t);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    return 0;
}

static int tty_spawn(Tty *t, const char *const argv[], const char *const env[])
{
    char *line = tty_command_line(argv), *block = tty_environment(env);
    int r = -1;

    InitializeCriticalSection(&t->lock);
    if (tty_load_api() != 0 || tty_open_console(t) != 0)
        fprintf(stderr, "tty: no pseudo console (error %lu)\n",
                (unsigned long)GetLastError());
    else if (!line || !block || tty_run(t, line, block) != 0)
        fprintf(stderr, "tty: cannot start %s (error %lu)\n", argv[0],
                (unsigned long)GetLastError());
    else
        r = 0;
    free(line);
    free(block);
    return r;
}

static void tty_check_exit(Tty *t)
{
    DWORD code;
    if (!t->exited && t->process &&
        WaitForSingleObject(t->process, 0) == WAIT_OBJECT_0 &&
        GetExitCodeProcess(t->process, &code)) {
        t->exited = 1;
        t->exit_code = (int)code;
        t->last_output = plat_now_ms(); /* the rest may still be coming */
    }
}

/* Wait up to ms for output and emulate it. */
static void tty_step(Tty *t, int ms)
{
    char *bytes;
    size_t len;

    WaitForSingleObject(t->ready, (DWORD)ms);
    EnterCriticalSection(&t->lock);
    bytes = t->pending;
    len = t->pending_len;
    t->pending = NULL;
    t->pending_len = t->pending_cap = 0;
    t->eof = t->pending_eof;
    LeaveCriticalSection(&t->lock);
    if (len) {
        t->last_output = plat_now_ms();
        tty_feed(t, bytes, len);
    }
    free(bytes);
    tty_check_exit(t);
}

static void tty_stop(Tty *t)
{
    if (t->job)
        TerminateJobObject(t->job, 1);
    if (t->process) {
        TerminateProcess(t->process, 1);
        WaitForSingleObject(t->process, 2000);
        CloseHandle(t->process);
    }
    if (t->job)
        CloseHandle(t->job);
    if (t->in)
        CloseHandle(t->in);
    if (t->console)
        tty_close_console(t->console); /* ends the reader's input */
    if (t->reader) {
        WaitForSingleObject(t->reader, INFINITE);
        CloseHandle(t->reader);
    }
    if (t->out)
        CloseHandle(t->out);
    if (t->ready)
        CloseHandle(t->ready);
    DeleteCriticalSection(&t->lock);
    free(t->pending);
}

void tty_send_bytes(Tty *t, const char *bytes, size_t len)
{
    DWORD wrote;
    while (t && t->in && len && WriteFile(t->in, bytes, (DWORD)len, &wrote,
                                          NULL) && wrote) {
        bytes += wrote;
        len -= wrote;
    }
}

static void tty_tell_size(Tty *t)
{
    tty_resize_console(t->console, tty_coord(t->w, t->h));
}

#else

/* ---- pseudo terminal: POSIX ------------------------------------------- */

static struct winsize tty_winsize(int w, int h)
{
    struct winsize ws;
    memset(&ws, 0, sizeof ws);
    ws.ws_col = (unsigned short)w;
    ws.ws_row = (unsigned short)h;
    return ws;
}

/* Runs in the new process: make the terminal ours and start the program. */
static void tty_child(int slave, const char *const argv[],
                      const char *const env[])
{
    int sig;

    setsid();
    ioctl(slave, TIOCSCTTY, 0);
    dup2(slave, 0);
    dup2(slave, 1);
    dup2(slave, 2);
    if (slave > 2)
        close(slave);
    for (sig = 1; sig < 32; sig++) /* the test may ignore some */
        signal(sig, SIG_DFL);
    setenv("TERM", "xterm-256color", 1);
    setenv("COLORTERM", "truecolor", 1);
    unsetenv("NO_COLOR");
    unsetenv("CLUDO_COLOR");
    for (; env && *env; env++) {
        if (strchr(*env, '='))
            putenv((char *)(uintptr_t)*env);
        else
            unsetenv(*env);
    }
    execvp(argv[0], (char *const *)(uintptr_t)argv);
    _exit(127);
}

static int tty_spawn(Tty *t, const char *const argv[], const char *const env[])
{
    struct winsize ws = tty_winsize(t->w, t->h);
    const char *name;
    int slave = -1;

    t->fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (t->fd >= 0 && grantpt(t->fd) == 0 && unlockpt(t->fd) == 0 &&
        (name = ptsname(t->fd)) != NULL)
        slave = open(name, O_RDWR | O_NOCTTY);
    if (slave < 0) {
        fprintf(stderr, "tty: no pseudo terminal: %s\n", strerror(errno));
        return -1;
    }
    /* Later programs must not keep this terminal open. */
    fcntl(t->fd, F_SETFD, FD_CLOEXEC);
    fcntl(t->fd, F_SETFL, O_NONBLOCK);
    ioctl(slave, TIOCSWINSZ, &ws);
    fflush(NULL); /* or buffered text would be printed twice */
    t->pid = fork();
    if (t->pid == 0)
        tty_child(slave, argv, env);
    close(slave);
    if (t->pid < 0) {
        fprintf(stderr, "tty: cannot fork: %s\n", strerror(errno));
        return -1;
    }
    return 0;
}

static void tty_check_exit(Tty *t)
{
    int status;
    if (t->exited || t->pid <= 0 || waitpid(t->pid, &status, WNOHANG) <= 0)
        return;
    t->exited = 1;
    t->exit_code = WIFEXITED(status) ? WEXITSTATUS(status)
                                     : 128 + WTERMSIG(status);
    t->last_output = plat_now_ms(); /* the rest may still be coming */
}

/* Wait up to ms for output and emulate it. */
static void tty_step(Tty *t, int ms)
{
    struct pollfd p;
    char buf[8192];
    ssize_t n = 0;
    int rounds; /* bounded, so endless output cannot trap us here */

    p.fd = t->fd;
    p.events = POLLIN;
    p.revents = 0;
    if (t->eof) { /* the terminal is closed, only the exit is left */
        plat_sleep_ms((unsigned)(ms < 5 ? ms : 5));
    } else if (poll(&p, 1, ms) > 0) {
        for (rounds = 0; rounds < 64; rounds++) {
            n = read(t->fd, buf, sizeof buf);
            if (n <= 0)
                break;
            t->last_output = plat_now_ms();
            tty_feed(t, buf, (size_t)n);
        }
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR))
            t->eof = 1; /* Linux says EIO, others end of file */
    }
    tty_check_exit(t);
}

static void tty_stop(Tty *t)
{
    if (t->pid > 0) {
        kill(-t->pid, SIGKILL); /* its whole session, started by us */
        if (!t->exited)
            waitpid(t->pid, NULL, 0);
    }
    if (t->fd >= 0)
        close(t->fd);
}

void tty_send_bytes(Tty *t, const char *bytes, size_t len)
{
    int patience = 100;
    while (t && t->fd >= 0 && len && !t->eof && patience) {
        ssize_t n = write(t->fd, bytes, len);
        if (n > 0) {
            bytes += n;
            len -= (size_t)n;
        } else {
            plat_sleep_ms(10); /* the program is slow to read */
            patience--;
        }
    }
}

static void tty_tell_size(Tty *t)
{
    struct winsize ws = tty_winsize(t->w, t->h);
    ioctl(t->fd, TIOCSWINSZ, &ws);
}

#endif

/* ---- driving ---------------------------------------------------------- */

Tty *tty_start(const char *const argv[], const char *const env[], int w, int h)
{
    Tty *t = tty_new(w, h);
    if (!t)
        return NULL;
    if (tty_spawn(t, argv, env) != 0) {
        tty_close(t);
        return NULL;
    }
    return t;
}

void tty_close(Tty *t)
{
    if (!t)
        return;
    tty_stop(t);
    tty_free(t);
}

void tty_send(Tty *t, const char *keys)
{
    tty_send_bytes(t, keys, strlen(keys));
}

static void tty_mouse(Tty *t, int button, int x, int y, int press)
{
    char s[48];
    snprintf(s, sizeof s, "\x1b[<%d;%d;%d%c", button, x + 1, y + 1,
             press ? 'M' : 'm');
    tty_send(t, s);
}

void tty_click(Tty *t, int x, int y)
{
    tty_mouse(t, 0, x, y, 1);
    tty_mouse(t, 0, x, y, 0);
}

void tty_hover(Tty *t, int x, int y)
{
    tty_mouse(t, 35, x, y, 1);
}

void tty_wheel(Tty *t, int x, int y, int up)
{
    tty_mouse(t, up ? 64 : 65, x, y, 1);
}

int tty_click_text(Tty *t, const char *text)
{
    int x, y;
    if (!tty_find(t, text, &x, &y))
        return 0;
    tty_click(t, x + text_width(text) / 2, y);
    return 1;
}

/* The program ended and everything it printed was read. */
static int tty_finished(const Tty *t)
{
    return t->exited &&
           (t->eof || plat_now_ms() - t->last_output >= TTY_DRAIN_MS);
}

/* Emulate output until ms have passed (returns 0) or done() says so. */
static int tty_until(Tty *t, int (*done)(Tty *, const void *),
                     const void *arg, int ms)
{
    uint64_t end = plat_now_ms() + (uint64_t)(ms > 0 ? ms : 0);
    if (!t)
        return 0;
    for (;;) {
        uint64_t now;
        int over;
        tty_step(t, 0);
        over = tty_finished(t);
        /* Do not judge a frame that is only half drawn. */
        if ((!t->syncing || over) && done(t, arg))
            return 1;
        now = plat_now_ms();
        if (now >= end || over)
            return 0;
        now = end - now;
        tty_step(t, now < TTY_SLICE_MS ? (int)now : TTY_SLICE_MS);
    }
}

static int tty_never(Tty *t, const void *arg)
{
    (void)t;
    (void)arg;
    return 0;
}

static int tty_shows(Tty *t, const void *arg)
{
    return tty_find(t, arg, NULL, NULL);
}

static int tty_hides(Tty *t, const void *arg)
{
    return !tty_find(t, arg, NULL, NULL);
}

static int tty_is_quiet(Tty *t, const void *arg)
{
    return plat_now_ms() - t->last_output >= *(const uint64_t *)arg;
}

static int tty_has_ended(Tty *t, const void *arg)
{
    (void)arg;
    return tty_finished(t);
}

int tty_pump(Tty *t, int ms)
{
    tty_until(t, tty_never, NULL, ms);
    return t && !tty_finished(t);
}

int tty_wait_text(Tty *t, const char *text, int ms)
{
    return tty_until(t, tty_shows, text, ms);
}

int tty_wait_gone(Tty *t, const char *text, int ms)
{
    return tty_until(t, tty_hides, text, ms);
}

int tty_wait_quiet(Tty *t, int quiet_ms, int ms)
{
    uint64_t quiet = (uint64_t)quiet_ms;
    if (t)
        t->last_output = plat_now_ms(); /* silence counts from here */
    return tty_until(t, tty_is_quiet, &quiet, ms);
}

int tty_wait_exit(Tty *t, int ms)
{
    return tty_until(t, tty_has_ended, NULL, ms) ? t->exit_code : -1;
}

int tty_exit_code(Tty *t)
{
    if (!t)
        return -1;
    tty_check_exit(t);
    return t->exit_code;
}

void tty_resize(Tty *t, int w, int h)
{
    if (t && w > 0 && h > 0 && tty_set_size(t, w, h) == 0)
        tty_tell_size(t);
}

/* ---- looking ---------------------------------------------------------- */

int tty_width(const Tty *t)
{
    return t ? t->w : 0;
}

int tty_height(const Tty *t)
{
    return t ? t->h : 0;
}

const TtyCell *tty_cell(const Tty *t, int x, int y)
{
    if (!t || x < 0 || y < 0 || x >= t->w || y >= t->h)
        return NULL;
    return tty_at(t, x, y);
}

/* Row y with all its spaces, in t->row. Returns the length. */
static size_t tty_read_row(Tty *t, int y)
{
    size_t n = 0;
    int x;
    for (x = 0; x < t->w; x++)
        if (tty_at(t, x, y)->ch)
            n += (size_t)utf8_encode(tty_at(t, x, y)->ch, t->row + n);
    t->row[n] = '\0';
    return n;
}

const char *tty_line(Tty *t, int y)
{
    size_t n;
    if (!t || y < 0 || y >= t->h)
        return "";
    n = tty_read_row(t, y);
    while (n && t->row[n - 1] == ' ')
        t->row[--n] = '\0';
    return t->row;
}

int tty_find(Tty *t, const char *text, int *x, int *y)
{
    int row;
    for (row = 0; t && row < t->h; row++) {
        char *at;
        tty_read_row(t, row);
        at = strstr(t->row, text);
        if (at) {
            *at = '\0'; /* what is left of it tells the column */
            if (x)
                *x = text_width(t->row);
            if (y)
                *y = row;
            return 1;
        }
    }
    return 0;
}

static size_t tty_dump_cell(char *out, size_t cap, const TtyCell *c)
{
    size_t n = (size_t)snprintf(
        out, cap, "\x1b[0%s%s%s;38;2;%d;%d;%d;48;2;%d;%d;%dm",
        c->attr & TTY_BOLD ? ";1" : "", c->attr & TTY_DIM ? ";2" : "",
        c->attr & TTY_UNDERLINE ? ";4" : "", (int)(c->fg >> 16 & 255),
        (int)(c->fg >> 8 & 255), (int)(c->fg & 255), (int)(c->bg >> 16 & 255),
        (int)(c->bg >> 8 & 255), (int)(c->bg & 255));
    return n + (size_t)utf8_encode(c->ch, out + n);
}

char *tty_dump(Tty *t, int with_color)
{
    const size_t per_cell = 56; /* the longest sequence and character */
    size_t cap, n = 0;
    char *out;
    int x, y;

    if (!t)
        return NULL;
    cap = ((size_t)t->w * per_cell + 8) * (size_t)t->h + 1;
    out = malloc(cap);
    for (y = 0; out && y < t->h; y++) {
        if (with_color) {
            for (x = 0; x < t->w; x++)
                if (tty_at(t, x, y)->ch)
                    n += tty_dump_cell(out + n, cap - n, tty_at(t, x, y));
            memcpy(out + n, "\x1b[0m", 4);
            n += 4;
        } else {
            const char *line = tty_line(t, y);
            memcpy(out + n, line, strlen(line));
            n += strlen(line);
        }
        out[n++] = '\n';
    }
    if (out)
        out[n] = '\0';
    return out;
}

int tty_cursor(const Tty *t, int *x, int *y)
{
    if (!t)
        return 0;
    if (x)
        *x = t->cur.x;
    if (y)
        *y = t->cur.y;
    return t->visible;
}

int tty_alt_screen(const Tty *t)
{
    return t ? t->alt : 0;
}

const char *tty_title(const Tty *t)
{
    return t ? t->title : "";
}

int tty_bells(const Tty *t)
{
    return t ? t->bells : 0;
}
