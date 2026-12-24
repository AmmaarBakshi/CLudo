/* screen.h - an off-screen grid of coloured cells with minimal updates.
 *
 * Draw a whole frame, then scr_present() sends only the cells that changed,
 * so animation does not flicker. Drawing outside the grid or the clip
 * rectangle is ignored. Only single-column glyphs are supported.
 */
#ifndef CLUDO_SCREEN_H
#define CLUDO_SCREEN_H

#include <stdint.h>

#include "term.h"

typedef uint32_t Color; /* 0xRRGGBB */
#define RGB(r, g, b) \
    (((Color)(r) << 16) | ((Color)(g) << 8) | (Color)(b))
#define COL_KEEP 0xFFFFFFFFu /* leave the existing fg or bg as it is */

enum { ATTR_BOLD = 1, ATTR_UNDER = 2, ATTR_DIM = 4 };

typedef struct {
    uint32_t ch;
    Color fg, bg;
    uint8_t attr;
} Cell;

int scr_init(int w, int h, ColorDepth depth); /* 0 ok, -1 out of memory */
void scr_free(void);
int scr_resize(int w, int h);  /* forces a full repaint                 */
void scr_set_depth(ColorDepth depth);
void scr_set_ascii(int on);    /* map box/block/pip glyphs to ASCII     */
/* What the terminal can show, for code that draws plainer shapes when colour
 * or block glyphs are missing. */
ColorDepth scr_depth(void);
int scr_ascii(void);
int scr_width(void);
int scr_height(void);
void scr_invalidate(void);     /* next present repaints everything      */

void scr_clear(Color bg);
void scr_clip(int x, int y, int w, int h); /* intersect later drawing   */
void scr_unclip(void);
void scr_put(int x, int y, uint32_t ch, Color fg, Color bg, uint8_t attr);
void scr_fill(int x, int y, int w, int h, Color bg);
/* Returns the number of columns written. */
int scr_text(int x, int y, Color fg, Color bg, uint8_t attr, const char *s);
int scr_textf(int x, int y, Color fg, Color bg, uint8_t attr,
              const char *fmt, ...)
#ifdef __GNUC__
    __attribute__((format(printf, 6, 7)))
#endif
    ;
const Cell *scr_at(int x, int y);   /* NULL outside the grid            */
void scr_dim_all(int percent);      /* darken the frame behind a dialog */

void scr_present(void);             /* diff against the last frame      */

/* Whole frame as text, for tests and screenshots. with_color adds SGR codes.
 * Returns malloc'd memory, or NULL. */
char *scr_dump(int with_color);

/* percent 0 = a, 100 = b. */
Color col_mix(Color a, Color b, int percent);
/* Black or white, whichever reads better on bg. */
Color col_on(Color bg);

#endif
