/* pages.c - settings, help and statistics. */
#include <stdio.h>
#include <string.h>

#include "app.h"

/* ---- settings --------------------------------------------------------- */

enum {
    SET_NAME = 1, SET_THEME, SET_SPEED, SET_SOUND, SET_AUTO_ROLL,
    SET_AUTO_MOVE, SET_HINTS, SET_ASCII, SET_TIMER, SET_DONE
};

static const char *const speed_name[] = {"Slow", "Normal", "Fast", "Instant"};
static const uint8_t timer_choice[] = {0, 15, 30, 45, 60, 90};
#define TIMERS ((int)sizeof timer_choice)

static void add_toggle(Form *f, int id, const char *label, const char *help,
                       int on)
{
    form_add(f, ROW_TOGGLE, id, label, help)->on = on;
}

static void settings_rows(Form *f)
{
    const Config *c = &app.cfg;
    Row *r;
    form_begin(f);
    r = form_add(f, ROW_TEXT, SET_NAME, "Your name", "Shown to other players.");
    snprintf(r->value, sizeof r->value, "%s", c->name);
    r = form_add(f, ROW_CHOICE, SET_THEME, "Theme", "Colours of the whole game.");
    snprintf(r->value, sizeof r->value, "%s", app.t->name);
    r = form_add(f, ROW_CHOICE, SET_SPEED, "Animation speed",
                 "How fast dice and tokens move.");
    snprintf(r->value, sizeof r->value, "%s", speed_name[c->speed & 3]);
    add_toggle(f, SET_SOUND, "Sound", "Terminal bell on captures and wins.",
               c->sound);
    add_toggle(f, SET_AUTO_ROLL, "Roll for me",
               "Roll automatically when your turn starts.", c->auto_roll);
    add_toggle(f, SET_AUTO_MOVE, "Move for me",
               "Move automatically when there is only one choice.",
               c->auto_move);
    add_toggle(f, SET_HINTS, "Show landing square",
               "Mark where the selected token would land.", c->hints);
    add_toggle(f, SET_ASCII, "Plain ASCII",
               "For terminals whose font lacks box and block symbols.",
               c->ascii);
    r = form_add(f, ROW_CHOICE, SET_TIMER, "Wi-Fi turn limit",
                 "Default for games you host. A bot moves when time is up.");
    if (c->turn_secs)
        snprintf(r->value, sizeof r->value, "%d s", c->turn_secs);
    else
        snprintf(r->value, sizeof r->value, "Off");
    form_add(f, ROW_GAP, 0, "", NULL);
    form_add(f, ROW_ACTION, SET_DONE, "Done", "Settings are saved.");
}

static int cycle_timer(int current, int dir)
{
    int i;
    for (i = 0; i < TIMERS && timer_choice[i] != current; i++) {
    }
    if (i == TIMERS)
        i = 0;
    return timer_choice[(i + dir + TIMERS) % TIMERS];
}

static void settings_change(int id, int dir)
{
    Config *c = &app.cfg;
    switch (id) {
    case SET_NAME:
        app_prompt("Your name", "Up to 16 characters", c->name, NAME_CAP);
        break;
    case SET_THEME:
        c->theme = (uint8_t)((c->theme + dir + theme_count()) % theme_count());
        app_apply_config();
        break;
    case SET_SPEED:     c->speed = (uint8_t)((c->speed + dir + 4) % 4); break;
    case SET_SOUND:     c->sound = !c->sound; app_bell(); break;
    case SET_AUTO_ROLL: c->auto_roll = !c->auto_roll; break;
    case SET_AUTO_MOVE: c->auto_move = !c->auto_move; break;
    case SET_HINTS:     c->hints = !c->hints; break;
    case SET_ASCII:     c->ascii = !c->ascii; app_apply_config(); break;
    case SET_TIMER:
        c->turn_secs = (uint8_t)cycle_timer(c->turn_secs, dir);
        break;
    default:
        break;
    }
}

/* A strip of the four seat colours, to judge a theme at a glance. */
static void draw_swatches(int x, int y)
{
    int i;
    for (i = 0; i < LUDO_SEATS; i++) {
        scr_text(x + i * 11, y, app.t->seat[i], app.t->panel, 0, "██");
        scr_text(x + i * 11 + 3, y, app.t->seat_light[i], app.t->panel, 0,
                 ludo_color_name[i]);
    }
}

void page_settings(void)
{
    Form f;
    memset(&f, 0, sizeof f);
    while (!app.quit) {
        Key k;
        FormAction a;
        Row *sel;
        Rect in = app_dialog("Settings", 60, 19), list;
        settings_rows(&f);
        list = in;
        list.y += 1;
        list.h = 11;
        form_draw(app.t, &f, list, 1);
        sel = form_selected(&f);
        ui_rule(app.t, in.x, in.y + 13, in.w);
        draw_swatches(in.x + 2, in.y + 14);
        if (sel && sel->help)
            ui_fit(in.x + 2, in.y + 15, in.w - 4, app.t->dim, app.t->panel, 0,
                   sel->help);
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            break;
        a = form_key(&f, &k);
        sel = form_selected(&f);
        if (a == FORM_NONE || !sel)
            continue;
        if (sel->id == SET_DONE)
            break;
        settings_change(sel->id, a == FORM_PREV ? -1 : 1);
    }
    if (app_save_config() != 0)
        app_toast("Settings could not be saved");
}

/* ---- help ------------------------------------------------------------- */

typedef struct {
    const char *title;
    const char *text[7];
} HelpPage;

static const HelpPage help_pages[] = {
    {"The goal",
     {"Bring all four tokens from your yard, once around the board clockwise, "
      "up your coloured column and into the centre. First one home wins; the "
      "others play on for the next places.",
      "Roll a 6 to bring a token out of the yard onto your start square. A 6 "
      "also gives you another roll, unless no token can use it.",
      "You need the exact number to step into the centre."}},
    {"Capturing and safety",
     {"Land on an opponent's token to send it back to its yard. You earn "
      "another roll.",
      "Coloured start squares and star squares are safe: nobody is captured "
      "there and different colours can share them.",
      "Two of your tokens on one square form a block. Opponents can neither "
      "land on it nor pass it.",
      "A third 6 in a row does not count and ends your turn."}},
    {"House rules",
     {"Quick: one token starts on the board, a 1 also releases and two "
      "tokens home are enough.",
      "Master: your home column stays closed until you have captured a token. "
      "Until then your tokens go around again and cannot form blocks.",
      "Teams: Red and Yellow play against Green and Blue. Partners never "
      "capture each other. When your tokens are home, you roll for your "
      "partner.",
      "Every rule can be switched separately when you set up a game."}},
    {"Keys",
     {"Space or Enter: roll the dice, or move the marked token.",
      "1 2 3 4: move that token at once.   Arrows or Tab: mark another token.",
      "H: ask for a hint.   F: animation speed.   C: next colour theme.",
      "T: chat in a Wi-Fi game.   Esc: menu, saving and leaving.",
      "The mouse works too: click the dice to roll, a token to move it and "
      "any menu row to use it."}},
    {"Playing over Wi-Fi",
     {"One player chooses \"Host a Wi-Fi game\". The others, on the same "
      "network, choose \"Join a Wi-Fi game\" and pick it from the list.",
      "If the list stays empty, type the address shown on the host's screen. "
      "Guest networks often keep devices apart.",
      "The first time, the host's firewall may ask whether CLudo may use the "
      "network: allow it, for public networks too.",
      "If somebody loses the connection, a bot plays for them until they are "
      "back."}},
};
#define HELP_PAGES ((int)(sizeof help_pages / sizeof help_pages[0]))

static void draw_help(Rect in, int page)
{
    const HelpPage *p = &help_pages[page];
    int y = in.y + 1, i, x;
    char num[16];
    for (i = 0; i < 7 && p->text[i]; i++) {
        scr_text(in.x, y, app.t->seat[i % LUDO_SEATS], app.t->panel, 0, "●");
        y += ui_wrap(in.x + 2, y, in.w - 2, in.y + in.h - 2 - y, app.t->text,
                     app.t->panel, 0, p->text[i]) + 1;
    }
    x = ui_key(app.t, in.x, in.y + in.h - 1, "←→", "page");
    ui_key(app.t, x, in.y + in.h - 1, "Esc", "close");
    snprintf(num, sizeof num, "%d / %d", page + 1, HELP_PAGES);
    ui_right(in.x + in.w, in.y + in.h - 1, app.t->dim, app.t->panel, 0, num);
}

void page_help(void)
{
    int page = 0;
    while (!app.quit) {
        Key k;
        draw_help(app_dialog(help_pages[page].title, 72, 20), page);
        if (!app_step(&k))
            continue;
        if (k.type == KEY_LEFT || k.type == KEY_PGUP || k.type == KEY_WHEEL_UP)
            page = (page + HELP_PAGES - 1) % HELP_PAGES;
        else if (k.type == KEY_RIGHT || k.type == KEY_PGDN ||
                 k.type == KEY_ENTER || k.type == KEY_CLICK ||
                 k.type == KEY_WHEEL_DOWN || k.type == KEY_CHAR)
            page = (page + 1) % HELP_PAGES;
        else if (k.type == KEY_ESC)
            return;
    }
}

/* ---- statistics ------------------------------------------------------- */

static void stat_line(Rect in, int row, const char *label, uint32_t value)
{
    char num[16];
    scr_text(in.x + 1, in.y + row, app.t->dim, app.t->panel, 0, label);
    snprintf(num, sizeof num, "%u", (unsigned)value);
    ui_right(in.x + in.w - 1, in.y + row, app.t->text, app.t->panel, ATTR_BOLD,
             num);
}

static void win_line(Rect in, int row, const char *label, uint32_t won,
                     uint32_t played, Color c)
{
    int pct = played ? (int)((uint64_t)won * 100 / played) : 0;
    scr_text(in.x + 1, in.y + row, app.t->text, app.t->panel, 0, label);
    ui_bar(in.x + 17, in.y + row, 16, pct, c, app.t->edge);
    scr_textf(in.x + 35, in.y + row, app.t->dim, app.t->panel, 0,
              "%3d%%  %u of %u", pct, (unsigned)won, (unsigned)played);
}

void page_stats(void)
{
    const Stats *s = &app.stats;
    while (!app.quit) {
        Key k;
        int x;
        Rect in = app_dialog("Your statistics", 58, 18);
        win_line(in, 1, "Against bots", s->won[MODE_BOTS],
                 s->played[MODE_BOTS], app.t->seat[LUDO_GREEN]);
        win_line(in, 2, "Over Wi-Fi", s->won[MODE_LAN], s->played[MODE_LAN],
                 app.t->seat[LUDO_BLUE]);
        stat_line(in, 4, "Games on one device", s->played[MODE_LOCAL]);
        stat_line(in, 5, "Winning streak", s->streak);
        stat_line(in, 6, "Best streak", s->best_streak);
        stat_line(in, 7, "Fastest win in turns", s->fastest_win);
        stat_line(in, 9, "Tokens captured", s->captures);
        stat_line(in, 10, "Tokens lost", s->losses);
        stat_line(in, 11, "Tokens brought home", s->tokens_home);
        stat_line(in, 12, "Sixes rolled", s->sixes);
        x = ui_key(app.t, in.x, in.y + 15, "X", "reset");
        ui_key(app.t, x, in.y + 15, "Esc", "close");
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC || k.type == KEY_ENTER)
            return;
        if (k.type == KEY_CHAR && (k.ch == 'x' || k.ch == 'X') &&
            app_confirm("Reset statistics", "Set all numbers back to zero?",
                        "Reset", "Keep")) {
            memset(&app.stats, 0, sizeof app.stats);
            stats_save(&app.stats);
        }
    }
}
