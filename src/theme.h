/* theme.h - named palettes. */
#ifndef CLUDO_THEME_H
#define CLUDO_THEME_H

#include "engine.h"
#include "screen.h"

typedef struct {
    const char *name;
    Color bg;                      /* window background                    */
    Color panel, edge, shadow;     /* boxes                                */
    Color text, dim, accent;       /* accent = titles, selection           */
    Color sel_bg, sel_fg;          /* selected menu row                    */
    Color good, warn, bad;
    Color cell_a, cell_b;          /* alternating track squares            */
    Color board;                   /* board background between the arms    */
    Color star;                    /* star glyph on safe squares           */
    Color die_face, die_pip, die_edge;
    Color seat[LUDO_SEATS];        /* main colour                          */
    Color seat_dark[LUDO_SEATS];   /* yards, home columns                  */
    Color seat_light[LUDO_SEATS];  /* highlights and names on dark panels  */
} Theme;

int theme_count(void);
const Theme *theme_get(int index); /* clamped */

#endif
