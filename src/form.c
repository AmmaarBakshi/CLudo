/* form.c - a list of rows driven by arrow keys or the mouse. */
#include <string.h>

#include "form.h"
#include "text.h"

static int selectable(const Row *r)
{
    return r->kind != ROW_HEAD && r->kind != ROW_GAP;
}

void form_begin(Form *f)
{
    f->count = 0;
}

Row *form_add(Form *f, RowKind kind, int id, const char *label,
              const char *help)
{
    Row *r = &f->row[f->count < FORM_MAX ? f->count++ : FORM_MAX - 1];
    memset(r, 0, sizeof *r);
    r->kind = kind;
    r->id = id;
    r->label = label;
    r->help = help;
    return r;
}

/* Move the selection by dir until it rests on a selectable row; wraps. */
static void form_move(Form *f, int dir)
{
    int i, s = f->sel;
    for (i = 0; i < f->count; i++) {
        s = (s + dir + f->count) % f->count;
        if (selectable(&f->row[s])) {
            f->sel = s;
            return;
        }
    }
}

Row *form_selected(Form *f)
{
    if (!f->count)
        return NULL;
    if (f->sel < 0 || f->sel >= f->count)
        f->sel = 0;
    if (!selectable(&f->row[f->sel]))
        form_move(f, 1);
    return selectable(&f->row[f->sel]) ? &f->row[f->sel] : NULL;
}

static void draw_value(const Theme *t, const Row *r, Rect line, int sel,
                       Color bg)
{
    int right = line.x + line.w - 1;
    /* The selection bar is bright, so everything on it uses its own ink. */
    Color text = sel ? t->sel_fg : t->text;
    Color soft = sel ? col_mix(t->sel_fg, t->sel_bg, 18) : t->dim;
    uint8_t attr = sel ? ATTR_BOLD : 0;
    if (r->kind == ROW_TOGGLE) {
        ui_right(right, line.y, sel ? text : r->on ? t->good : t->dim, bg,
                 attr, r->on ? "● on " : "○ off");
    } else if (r->kind == ROW_CHOICE) {
        int w = text_width(r->value);
        ui_right(right, line.y, soft, bg, attr, "▸");
        ui_right(right - 2, line.y, text, bg, attr, r->value);
        scr_text(right - 4 - w, line.y, soft, bg, attr, "◂");
    } else if (r->value[0]) {
        ui_right(right, line.y, r->kind == ROW_TEXT ? text : soft, bg, 0,
                 r->value);
    }
}

static void draw_row(const Theme *t, const Row *r, Rect line, int sel)
{
    Color bg = sel ? t->sel_bg : t->panel;
    Color fg = sel ? t->sel_fg : t->text;
    int x = line.x + 1;

    if (r->kind == ROW_GAP)
        return;
    if (r->kind == ROW_HEAD) {
        int w = scr_text(x, line.y, t->accent, t->panel, ATTR_BOLD, r->label);
        ui_rule(t, x + w + 1, line.y, line.w - w - 3);
        return;
    }
    scr_fill(line.x, line.y, line.w, 1, bg);
    if (sel)
        scr_text(line.x, line.y, t->accent, bg, ATTR_BOLD, "▌");
    if (r->tinted) {
        scr_text(x + 1, line.y, r->tint, bg, ATTR_BOLD, "●");
        x += 2;
    }
    scr_text(x + 1, line.y, fg, bg, sel ? ATTR_BOLD : 0, r->label);
    draw_value(t, r, line, sel, bg);
}

void form_draw(const Theme *t, Form *f, Rect r, int focused)
{
    int i;
    f->area = r;
    form_selected(f);
    if (f->top > f->sel)
        f->top = f->sel;
    if (f->sel >= f->top + r.h)
        f->top = f->sel - r.h + 1;
    if (f->top > f->count - r.h)
        f->top = f->count - r.h;
    if (f->top < 0)
        f->top = 0;
    /* Show a section title together with its first row. */
    if (f->top == 1 && !selectable(&f->row[0]))
        f->top = f->sel < r.h ? 0 : 1;
    for (i = 0; i < r.h && f->top + i < f->count; i++) {
        Rect line = {r.x, r.y + i, r.w, 1};
        draw_row(t, &f->row[f->top + i], line,
                 focused && f->top + i == f->sel);
    }
    if (f->top > 0)
        scr_text(r.x + r.w - 1, r.y, t->accent, COL_KEEP, 0, "▲");
    if (f->top + r.h < f->count)
        scr_text(r.x + r.w - 1, r.y + r.h - 1, t->accent, COL_KEEP, 0, "▼");
}

static FormAction press(const Row *r)
{
    return r->kind == ROW_CHOICE ? FORM_NEXT : FORM_PRESS;
}

FormAction form_key(Form *f, const Key *k)
{
    Row *r = form_selected(f);
    int hit = -1;

    if (!r)
        return FORM_NONE;
    if (k->type == KEY_CLICK || k->type == KEY_HOVER) {
        if (rect_has(f->area, k->x, k->y))
            hit = f->top + k->y - f->area.y;
        if (hit < 0 || hit >= f->count || !selectable(&f->row[hit]))
            return FORM_NONE;
        f->sel = hit;
        if (k->type == KEY_HOVER)
            return FORM_NONE;
        r = &f->row[hit];
        if (r->kind == ROW_CHOICE) { /* the left arrow goes back */
            int arrow = f->area.x + f->area.w - 5 - text_width(r->value);
            return k->x >= arrow - 1 && k->x <= arrow + 1 ? FORM_PREV
                                                          : FORM_NEXT;
        }
        return FORM_PRESS;
    }
    switch (k->type) {
    case KEY_UP:
    case KEY_WHEEL_UP:
        form_move(f, -1);
        return FORM_NONE;
    case KEY_DOWN:
    case KEY_WHEEL_DOWN:
        form_move(f, 1);
        return FORM_NONE;
    case KEY_LEFT:
        return r->kind == ROW_CHOICE ? FORM_PREV
               : r->kind == ROW_TOGGLE ? FORM_PRESS : FORM_NONE;
    case KEY_RIGHT:
        return r->kind == ROW_CHOICE ? FORM_NEXT
               : r->kind == ROW_TOGGLE ? FORM_PRESS : FORM_NONE;
    case KEY_ENTER:
        return press(r);
    case KEY_CHAR:
        return k->ch == ' ' ? press(r) : FORM_NONE;
    default:
        return FORM_NONE;
    }
}
