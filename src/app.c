/* app.c - frame loop, dialogs and the decorative backdrop. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "plat.h"
#include "text.h"

#define FRAME_MS 33

App app;

int app_start(void)
{
    int w, h;
    if (term_init() != 0)
        return -1;
    term_size(&w, &h);
    if (scr_init(w, h, term_color_depth()) != 0) {
        term_restore();
        return -1;
    }
    term_title("CLudo");
    app.now = plat_now_ms();
    app_apply_config();
    app_set_scene(NULL, NULL);
    return 0;
}

void app_stop(void)
{
    term_restore();
    scr_free();
}

void app_apply_config(void)
{
    app.t = theme_get(app.cfg.theme);
    scr_set_ascii(app.cfg.ascii);
    scr_invalidate();
}

int app_save_config(void)
{
    Config c = app.cfg;
    if (app.cfg_locked)
        return -1;
    /* What still is as the command line set it was meant for this time only. */
    if (strcmp(c.name, app.given.name) == 0)
        text_copy(c.name, sizeof c.name, app.file.name);
    if (c.theme == app.given.theme)
        c.theme = app.file.theme;
    if (c.ascii == app.given.ascii)
        c.ascii = app.file.ascii;
    return config_save(&c);
}

void app_set_scene(void (*scene)(void *), void *ctx)
{
    app.scene = scene ? scene : app_backdrop;
    app.scene_ctx = ctx;
}

void app_scene(void)
{
    app.scene(app.scene_ctx);
}

/* Faint tokens drifting diagonally, so menus feel alive without shouting. */
void app_backdrop(void *ctx)
{
    const Theme *t = app.t;
    int w = scr_width(), h = scr_height(), i;
    (void)ctx;
    scr_clear(t->bg);
    for (i = 0; i < 26; i++) {
        uint64_t speed = 260u + (uint64_t)(i * 53 % 190);
        int x = (int)((i * 37u + app.now / speed) % (uint64_t)(w + 4)) - 2;
        int y = (int)((i * 17u + app.now / (speed * 3)) % (uint64_t)(h + 2)) - 1;
        Color c = col_mix(t->bg, t->seat[i % LUDO_SEATS], 16 + i % 3 * 7);
        scr_put(x, y, i % 5 == 0 ? 0x2605 : i % 2 ? 0x25CF : 0x25CB, c,
                COL_KEEP, 0);
    }
}

void app_toast(const char *text)
{
    text_copy(app.toast, sizeof app.toast, text);
    app.toast_until = app.now + 2600;
}

void app_bell(void)
{
    if (app.cfg.sound)
        term_bell();
}

static void draw_toast(void)
{
    const Theme *t = app.t;
    int w = text_width(app.toast) + 4;
    Rect r = {(scr_width() - w) / 2, 0, w, 1};
    if (!app.toast[0] || app.now >= app.toast_until)
        return;
    scr_fill(r.x, r.y, r.w, r.h, t->accent);
    ui_center(r, r.y, col_on(t->accent), t->accent, ATTR_BOLD, app.toast);
}

static void draw_too_small(void)
{
    const Theme *t = app.t;
    Rect all = {0, 0, scr_width(), scr_height()};
    char line[64];
    int y = all.h / 2 - 1;
    scr_clear(t->bg);
    ui_center(all, y, t->accent, t->bg, ATTR_BOLD, "Please enlarge the window");
    snprintf(line, sizeof line, "CLudo needs %dx%d, this is %dx%d", APP_MIN_W,
             APP_MIN_H, all.w, all.h);
    ui_center(all, y + 1, t->dim, t->bg, 0, line);
}

/* 1 = a key for the caller; resizing and quitting are dealt with here. */
static int accept_key(const Key *k)
{
    if (k->type == KEY_RESIZE) {
        int w, h;
        term_size(&w, &h);
        scr_resize(w, h);
        return 0;
    }
    if (k->type == KEY_QUIT) {
        app.quit = 1;
        return 0;
    }
    return 1;
}

int app_step(Key *k)
{
    static uint64_t shown_at;
    int got;
    app.now = plat_now_ms();
    /* Keys that are already waiting come first. Otherwise somebody holding a
     * key down would fill the queue faster than frames can empty it. */
    if (app.now - shown_at < FRAME_MS && term_read_key(k, 0))
        return accept_key(k);
    if (scr_width() < APP_MIN_W || scr_height() < APP_MIN_H)
        draw_too_small();
    else
        draw_toast();
    scr_present();
    shown_at = app.now;
    got = term_read_key(k, FRAME_MS);
    app.now = plat_now_ms();
    return got && accept_key(k);
}

Rect app_dialog(const char *title, int w, int h)
{
    Rect r = rect_center(w, h), in;
    app_scene();
    scr_dim_all(45);
    ui_shadow(app.t, r);
    ui_box(app.t, r, title, app.t->accent);
    in.x = r.x + 2;
    in.y = r.y + 1;
    in.w = r.w - 4;
    in.h = r.h - 2;
    return in;
}

static int is_char(const Key *k, char lower)
{
    return k->type == KEY_CHAR &&
           (k->ch == (uint32_t)lower || k->ch == (uint32_t)(lower - 32));
}

static Rect draw_button(int x, int y, const char *label, int sel)
{
    const Theme *t = app.t;
    Rect r = {x, y, text_width(label) + 4, 1};
    Color bg = sel ? t->accent : t->edge;
    scr_fill(r.x, r.y, r.w, 1, bg);
    scr_text(x + 2, y, col_on(bg), bg, sel ? ATTR_BOLD : 0, label);
    return r;
}

int app_confirm(const char *title, const char *text, const char *yes,
                const char *no)
{
    int sel = 1; /* the harmless answer is preselected */
    while (!app.quit) {
        Key k;
        Rect in = app_dialog(title, 52, 8), a, b;
        int total = text_width(yes) + text_width(no) + 11;
        ui_wrap(in.x, in.y + 1, in.w, 3, app.t->text, app.t->panel, 0, text);
        a = draw_button(in.x + (in.w - total) / 2, in.y + 5, yes, sel == 0);
        b = draw_button(a.x + a.w + 3, in.y + 5, no, sel == 1);
        if (!app_step(&k))
            continue;
        if (k.type == KEY_LEFT || k.type == KEY_RIGHT || k.type == KEY_TAB)
            sel = !sel;
        else if (k.type == KEY_ENTER || (k.type == KEY_CHAR && k.ch == ' '))
            return sel == 0;
        else if (k.type == KEY_ESC || is_char(&k, 'n'))
            return 0;
        else if (is_char(&k, 'y'))
            return 1;
        else if (k.type == KEY_CLICK && rect_has(a, k.x, k.y))
            return 1;
        else if (k.type == KEY_CLICK && rect_has(b, k.x, k.y))
            return 0;
    }
    return 0;
}

void app_message(const char *title, const char *text)
{
    while (!app.quit) {
        Key k;
        Rect in = app_dialog(title, 56, 9), b;
        ui_wrap(in.x, in.y + 1, in.w, 4, app.t->text, app.t->panel, 0, text);
        b = draw_button(in.x + (in.w - 6) / 2, in.y + 6, "OK", 1);
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ENTER || k.type == KEY_ESC ||
            (k.type == KEY_CHAR && k.ch == ' ') ||
            (k.type == KEY_CLICK && rect_has(b, k.x, k.y)))
            return;
    }
}

int app_prompt(const char *title, const char *label, char *buf, int cap)
{
    TextField f;
    field_init(&f, cap, buf);
    while (!app.quit) {
        Key k;
        Rect in = app_dialog(title, 56, 8);
        int x = in.x;
        scr_text(in.x, in.y + 1, app.t->dim, app.t->panel, 0, label);
        field_draw(app.t, &f, in.x, in.y + 2, in.w, 1, app.now);
        x = ui_key(app.t, x, in.y + 5, "Enter", "accept");
        ui_key(app.t, x, in.y + 5, "Esc", "cancel");
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            return 0;
        if (k.type == KEY_ENTER) {
            char clean[sizeof f.buf];
            if (!text_clean(clean, (size_t)cap, f.buf))
                return 0;
            text_copy(buf, (size_t)cap, clean);
            return 1;
        }
        field_key(&f, &k);
    }
    return 0;
}
