/* setup.c - choosing players and rules before a game. */
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "app.h"
#include "text.h"

enum { ID_KIND = 1, ID_NAME = 11, ID_START = 21, ID_ROOM, ID_TIMER };

const char *bot_name(int seat)
{
    static const char *const names[LUDO_SEATS] = {"Ruby", "Moss", "Sunny",
                                                  "Skye"};
    return names[seat];
}

static void name_seat(Lobby *lobby, int i)
{
    Seat *s = &lobby->seat[i];
    int j, first = 1;
    if (s->kind == SEAT_BOT) {
        text_copy(s->name, sizeof s->name, bot_name(i));
    } else if (s->kind == SEAT_LOCAL) {
        for (j = 0; j < LUDO_SEATS; j++)
            if (j != i && lobby->seat[j].kind == SEAT_LOCAL)
                first = 0;
        if (first)
            text_copy(s->name, sizeof s->name, app.cfg.name);
        else
            snprintf(s->name, sizeof s->name, "Player %c", '1' + i);
    } else {
        s->name[0] = '\0';
    }
}

void setup_defaults(Lobby *lobby, int lan)
{
    int i;
    memset(lobby, 0, sizeof *lobby);
    lobby->rules = app.cfg.rules;
    if (lan) {
        snprintf(lobby->room, sizeof lobby->room, "%s's room", app.cfg.name);
        lobby->turn_secs = app.cfg.turn_secs;
    }
    for (i = 0; i < LUDO_SEATS; i++) {
        Seat *s = &lobby->seat[i];
        s->level = AI_MEDIUM;
        s->online = 1;
        s->kind = lan ? (i == 0 ? SEAT_LOCAL : SEAT_OPEN)
                      : (i % 2 == 0 ? SEAT_LOCAL : SEAT_CLOSED);
        name_seat(lobby, i);
    }
}

/* What a seat can be set to, in the order the arrows step through. */
typedef struct { uint8_t kind, level; const char *label; } SeatChoice;

static const SeatChoice local_choices[] = {
    {SEAT_LOCAL, 0, "Human"},          {SEAT_BOT, AI_EASY, "Bot, easy"},
    {SEAT_BOT, AI_MEDIUM, "Bot, medium"}, {SEAT_BOT, AI_HARD, "Bot, hard"},
    {SEAT_CLOSED, 0, "Empty"},
};
static const SeatChoice lan_choices[] = {
    {SEAT_LOCAL, 0, "This device"},    {SEAT_OPEN, 0, "Open to join"},
    {SEAT_BOT, AI_EASY, "Bot, easy"},  {SEAT_BOT, AI_MEDIUM, "Bot, medium"},
    {SEAT_BOT, AI_HARD, "Bot, hard"},  {SEAT_CLOSED, 0, "Empty"},
};

static const SeatChoice *choices(int lan, int *count)
{
    *count = lan ? 6 : 5;
    return lan ? lan_choices : local_choices;
}

static int choice_index(const Seat *s, int lan)
{
    int n, i;
    const SeatChoice *c = choices(lan, &n);
    for (i = 0; i < n; i++)
        if (c[i].kind == s->kind &&
            (s->kind != SEAT_BOT || c[i].level == s->level))
            return i;
    return 0;
}

void setup_change_seat(Lobby *lobby, int i, int lan, int dir)
{
    int n;
    const SeatChoice *c = choices(lan, &n);
    Seat *s = &lobby->seat[i];
    uint8_t before = s->kind;
    const SeatChoice *next = &c[(choice_index(s, lan) + dir + n) % n];
    s->kind = next->kind;
    s->level = next->level;
    if (s->kind != before)
        name_seat(lobby, i);
}

const char *setup_seat_label(const Seat *s, int lan)
{
    int n;
    return choices(lan, &n)[choice_index(s, lan)].label;
}

static void seat_rows(Form *f, const Lobby *lobby, int lan)
{
    int i;
    Row *r;
    form_begin(f);
    form_add(f, ROW_HEAD, 0, "Players", NULL);
    for (i = 0; i < LUDO_SEATS; i++) {
        const Seat *s = &lobby->seat[i];
        r = form_add(f, ROW_CHOICE, ID_KIND + i, ludo_color_name[i],
                     "Left and right: person, bot or empty.");
        r->tinted = 1;
        r->tint = app.t->seat[i];
        snprintf(r->value, sizeof r->value, "%s", setup_seat_label(s, lan));
        if (s->kind == SEAT_LOCAL || s->kind == SEAT_BOT) {
            r = form_add(f, ROW_TEXT, ID_NAME + i, "  name",
                         "Enter: change the name.");
            snprintf(r->value, sizeof r->value, "%s", s->name);
        } else {
            form_add(f, ROW_GAP, 0, "", NULL);
        }
    }
    if (lan) {
        form_add(f, ROW_HEAD, 0, "Room", NULL);
        r = form_add(f, ROW_TEXT, ID_ROOM, "Room name",
                     "What others see in their list of games.");
        snprintf(r->value, sizeof r->value, "%s", lobby->room);
        r = form_add(f, ROW_CHOICE, ID_TIMER, "Turn limit",
                     "A bot moves for players who take longer.");
        if (lobby->turn_secs)
            snprintf(r->value, sizeof r->value, "%d s", lobby->turn_secs);
        else
            snprintf(r->value, sizeof r->value, "Off");
    } else {
        form_add(f, ROW_GAP, 0, "", NULL);
    }
    form_add(f, ROW_ACTION, ID_START,
             lan ? "▶ Open the room" : "▶ Start the game",
             lan ? "Others can join as soon as the room is open."
                 : "The starting colour is chosen at random.");
}

const char *setup_problem(const Lobby *lobby, int with_open)
{
    int i, n = 0;
    for (i = 0; i < LUDO_SEATS; i++)
        n += lobby->seat[i].kind != SEAT_CLOSED &&
             (with_open || lobby->seat[i].kind != SEAT_OPEN);
    if (n < 2)
        return "At least two colours must play";
    if (lobby->rules.teams && n < LUDO_SEATS)
        return "Teams need all four colours";
    return NULL;
}

static int change_row(Lobby *lobby, int id, int lan, int dir)
{
    if (id >= ID_KIND && id < ID_KIND + LUDO_SEATS) {
        setup_change_seat(lobby, id - ID_KIND, lan, dir);
    } else if (id >= ID_NAME && id < ID_NAME + LUDO_SEATS) {
        app_prompt(ludo_color_name[id - ID_NAME], "Name, up to 16 characters",
                   lobby->seat[id - ID_NAME].name, NAME_CAP);
    } else if (id == ID_ROOM) {
        app_prompt("Room name", "What others see in their list", lobby->room,
                   LAN_ROOM_CAP);
    } else if (id == ID_TIMER) {
        int v = lobby->turn_secs + dir * 15;
        lobby->turn_secs = (uint8_t)(v < 0 ? 90 : v > 90 ? 0 : v);
    } else if (id == ID_START) {
        const char *problem = setup_problem(lobby, 1);
        if (problem)
            app_toast(problem);
        return !problem;
    } else {
        rules_edit(&lobby->rules, id, dir);
    }
    return 0;
}

typedef struct {
    Form side[2]; /* 0 = players, 1 = rules */
    int focus;
    const Lobby *lobby;
    int lan;
} Setup;

static void draw_setup(void *ctx)
{
    Setup *s = ctx;
    const Theme *t = app.t;
    Rect all = rect_center(78, 22), left, right;
    const Row *sel;
    int x, i;

    app_backdrop(NULL);
    seat_rows(&s->side[0], s->lobby, s->lan);
    form_begin(&s->side[1]);
    rules_add_rows(&s->side[1], &s->lobby->rules);

    left = all;
    left.w = 38;
    left.h = 19;
    right = left;
    right.x += 40;
    ui_box(t, left, s->lan ? "Host a Wi-Fi game" : "New game",
           s->focus ? t->edge : t->accent);
    ui_box(t, right, "House rules", s->focus ? t->accent : t->edge);
    for (i = 0; i < 2; i++) {
        Rect in = i ? right : left;
        in.x += 1;
        in.y += 2;
        in.w -= 2;
        in.h -= 3;
        form_draw(t, &s->side[i], in, s->focus == i);
    }
    sel = form_selected(&s->side[s->focus]);
    if (sel && sel->help)
        ui_center(all, all.y + 19, t->text, COL_KEEP, 0, sel->help);
    scr_fill(all.x, all.y + 21, all.w, 1, t->bg);
    x = all.x + 5;
    x = ui_key(t, x, all.y + 21, "↑↓", "select");
    x = ui_key(t, x, all.y + 21, "←→", "change");
    x = ui_key(t, x, all.y + 21, "Tab", "other side");
    x = ui_key(t, x, all.y + 21, "S", s->lan ? "open room" : "start");
    ui_key(t, x, all.y + 21, "Esc", "back");
}

int setup_screen(Lobby *lobby, int lan)
{
    Setup s;
    int result = 0;
    memset(&s, 0, sizeof s);
    s.lobby = lobby;
    s.lan = lan;
    app_set_scene(draw_setup, &s);
    while (!app.quit) {
        Key k;
        FormAction a;
        Row *sel;
        app_scene();
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            break;
        if (k.type == KEY_TAB || k.type == KEY_BACKTAB) {
            s.focus = !s.focus;
            continue;
        }
        if (k.type == KEY_CHAR && (k.ch == 's' || k.ch == 'S')) {
            if (change_row(lobby, ID_START, lan, 1)) {
                result = 1;
                break;
            }
            continue;
        }
        if (k.type == KEY_CLICK || k.type == KEY_HOVER) {
            if (rect_has(s.side[!s.focus].area, k.x, k.y))
                s.focus = !s.focus;
        }
        a = form_key(&s.side[s.focus], &k);
        sel = form_selected(&s.side[s.focus]);
        if (a != FORM_NONE && sel &&
            change_row(lobby, sel->id, lan, a == FORM_PREV ? -1 : 1)) {
            result = 1;
            break;
        }
    }
    if (result) { /* remember the rules for next time */
        app.cfg.rules = lobby->rules;
        config_save(&app.cfg);
    }
    app_set_scene(NULL, NULL);
    return result && !app.quit;
}
