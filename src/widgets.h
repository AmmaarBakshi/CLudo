/* widgets.h - reusable pieces of interface drawn onto the screen grid. */
#ifndef CLUDO_WIDGETS_H
#define CLUDO_WIDGETS_H

#include <stdint.h>

#include "screen.h"
#include "term.h"
#include "theme.h"

typedef struct { int x, y, w, h; } Rect;

int rect_has(Rect r, int x, int y);
Rect rect_center(int w, int h); /* centred on the screen */

/* Filled rounded box with an optional title set into the top edge. */
void ui_box(const Theme *t, Rect r, const char *title, Color edge);
void ui_shadow(const Theme *t, Rect r); /* soft shadow right and below */
void ui_rule(const Theme *t, int x, int y, int w); /* thin separator    */

void ui_center(Rect r, int y, Color fg, Color bg, uint8_t attr,
               const char *s); /* y is absolute */
void ui_right(int right_x, int y, Color fg, Color bg, uint8_t attr,
              const char *s);
/* Word-wrap into a width; max_lines limits height. Returns lines used. */
int ui_wrap(int x, int y, int w, int max_lines, Color fg, Color bg,
            uint8_t attr, const char *s);
/* Text cut to w columns with an ellipsis when it does not fit. */
void ui_fit(int x, int y, int w, Color fg, Color bg, uint8_t attr,
            const char *s);

/* Large animated CLUDO lettering in the four seat colours. Uses a one-line
 * version when the space is small. Returns its height. */
int ui_logo(const Theme *t, Rect r, uint64_t now_ms);

/* Smooth bar using eighth-blocks. */
void ui_bar(int x, int y, int w, int percent, Color fg, Color bg);

/* " R " in a key-cap plus a label. Returns the x after it plus spacing. */
int ui_key(const Theme *t, int x, int y, const char *key, const char *label);

/* Dice. value 1..6, or 0 for a blank face.
 * big: 9x5 cells with a border; small: 5x3. face tints the die body. */
void ui_die(const Theme *t, int x, int y, int value, int big, Color face);

/* Falling confetti over the current frame, for the victory screen. */
void ui_confetti(const Theme *t, Rect r, uint64_t now_ms);

/* One-line text input. */
typedef struct {
    char buf[128]; /* UTF-8 */
    int cap;       /* max bytes including terminator, <= sizeof buf */
    int cursor;    /* byte offset, always on a character boundary   */
} TextField;

void field_init(TextField *f, int cap, const char *initial);
int field_key(TextField *f, const Key *k); /* 1 if the key was used */
void field_draw(const Theme *t, const TextField *f, int x, int y, int w,
                int focused, uint64_t now_ms);

#endif
