/* main.c - command line and main menu. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai.h"
#include "app.h"
#include "plat.h"
#include "text.h"

typedef struct {
    int host, ascii;
    const char *join, *name, *theme, *color;
} Options;

/* ---- local games -------------------------------------------------------- */

static void play_local(const Lobby *lobby)
{
    PlayResult result = PLAY_REMATCH;
    while (result == PLAY_REMATCH && !app.quit) {
        Match *m = match_new_local(lobby->seat, &lobby->rules, -1, app.seed);
        if (!m) {
            app_message("New game", "The game could not be started.");
            return;
        }
        result = play_match(m);
        match_free(m);
    }
}

static void new_game(void)
{
    Lobby lobby;
    setup_defaults(&lobby, 0);
    if (setup_screen(&lobby, 0))
        play_local(&lobby);
}

static void quick_game(void)
{
    Lobby lobby;
    int i;
    setup_defaults(&lobby, 0);
    lobby.rules.teams = 0;
    for (i = 1; i < LUDO_SEATS; i++) {
        lobby.seat[i].kind = SEAT_BOT;
        lobby.seat[i].level = AI_MEDIUM;
        text_copy(lobby.seat[i].name, NAME_CAP, bot_name(i));
    }
    play_local(&lobby);
}

static void resume(int slot)
{
    SaveGame save;
    Lobby again;
    PlayResult result;
    Match *m;
    if (save_read(slot, &save) != 0) {
        app_message("Load game", "This saved game is damaged and cannot be "
                                 "opened.");
        return;
    }
    m = match_new_resume(&save, app.seed);
    if (!m)
        return;
    result = play_match(m);
    match_free(m);
    if (result == PLAY_REMATCH) {
        memset(&again, 0, sizeof again);
        memcpy(again.seat, save.seat, sizeof again.seat);
        again.rules = save.game.rules;
        play_local(&again);
    }
}

/* ---- load dialog -------------------------------------------------------- */

static void describe_save(int slot, char *out, size_t cap)
{
    SaveGame save;
    char when[32] = "";
    time_t at;
    struct tm *tm;
    if (save_read(slot, &save) != 0) {
        snprintf(out, cap, "empty");
        return;
    }
    at = (time_t)save.saved_at;
    tm = localtime(&at);
    if (tm)
        strftime(when, sizeof when, "%d %b %H:%M", tm);
    snprintf(out, cap, "turn %u, %s", (unsigned)save.game.turn_no, when);
}

static void load_game(void)
{
    static const char *const slot_name[] = {"Last game", "Slot 1", "Slot 2",
                                            "Slot 3", "Slot 4", "Slot 5"};
    Form f;
    char value[SAVE_SLOTS + 1][64];
    int i, stale = 1;
    memset(&f, 0, sizeof f);
    while (!app.quit) {
        Key k;
        Row *sel;
        int x;
        Rect in = app_dialog("Load game", 50, SAVE_SLOTS + 7), list = in;
        if (stale) /* reading files on every frame would be wasteful */
            for (i = 0; i <= SAVE_SLOTS; i++)
                describe_save(i, value[i], sizeof value[i]);
        stale = 0;
        form_begin(&f);
        for (i = 0; i <= SAVE_SLOTS; i++)
            text_copy(form_add(&f, ROW_ACTION, i + 1, slot_name[i], NULL)->value,
                      sizeof f.row[0].value, value[i]);
        list.y += 1;
        list.h = SAVE_SLOTS + 1;
        form_draw(app.t, &f, list, 1);
        x = ui_key(app.t, in.x, in.y + SAVE_SLOTS + 3, "Enter", "load");
        x = ui_key(app.t, x, in.y + SAVE_SLOTS + 3, "Del", "delete");
        ui_key(app.t, x, in.y + SAVE_SLOTS + 3, "Esc", "back");
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            return;
        sel = form_selected(&f);
        if (!sel || strcmp(value[sel->id - 1], "empty") == 0) {
            form_key(&f, &k);
            continue;
        }
        if (k.type == KEY_DELETE) {
            if (app_confirm("Delete", "Delete this saved game?", "Delete",
                            "Keep"))
                save_delete(sel->id - 1);
            stale = 1;
        } else if (form_key(&f, &k) == FORM_PRESS) {
            sel = form_selected(&f);
            if (strcmp(value[sel->id - 1], "empty") == 0)
                continue;
            resume(sel->id - 1);
            return;
        }
    }
}

/* ---- main menu ---------------------------------------------------------- */

enum {
    M_CONTINUE = 1, M_BOTS, M_NEW, M_HOST, M_JOIN, M_LOAD, M_HELP, M_STATS,
    M_SETTINGS, M_QUIT
};

static void menu_rows(Form *f, int can_continue)
{
    static const struct { int id; const char *label, *note; } items[] = {
        {M_CONTINUE, "Continue", "your last game"},
        {M_BOTS, "Quick game", "you and three bots"},
        {M_NEW, "Play on this device", "2 to 4 players, bots"},
        {M_HOST, "Host a Wi-Fi game", "others join you"},
        {M_JOIN, "Join a Wi-Fi game", "find a host nearby"},
        {M_LOAD, "Load game", ""},
        {M_HELP, "How to play", ""},
        {M_STATS, "Statistics", ""},
        {M_SETTINGS, "Settings", ""},
        {M_QUIT, "Quit", ""},
    };
    size_t i;
    form_begin(f);
    for (i = 0; i < sizeof items / sizeof items[0]; i++) {
        Row *r;
        if (items[i].id == M_CONTINUE && !can_continue)
            continue;
        r = form_add(f, ROW_ACTION, items[i].id, items[i].label, NULL);
        r->tinted = 1;
        r->tint = app.t->seat[i % LUDO_SEATS];
        text_copy(r->value, sizeof r->value, items[i].note);
    }
}

static void draw_menu(Form *f)
{
    const Theme *t = app.t;
    int rows = f->count, w = 50, logo_room = scr_height() - rows - 5;
    Rect all = {0, 0, scr_width(), scr_height()}, box;
    int logo_h, top;
    app_backdrop(NULL);
    if (logo_room > 9)
        logo_room = 9;
    top = (scr_height() - (logo_room + rows + 4)) / 2;
    logo_h = ui_logo(t, (Rect){(all.w - 70) / 2, top + 1, 70, logo_room - 1},
                     app.now);
    box = (Rect){(all.w - w) / 2, top + 1 + logo_h + 1, w, rows + 2};
    ui_shadow(t, box);
    ui_box(t, box, NULL, t->edge);
    form_draw(t, f, (Rect){box.x + 1, box.y + 1, w - 2, rows}, 1);
    ui_center(all, box.y + box.h + 1, t->dim, COL_KEEP, 0,
              "↑↓ select   Enter open   v" CLUDO_VERSION);
}

/* 0 = quit. */
static int open_item(int id)
{
    switch (id) {
    case M_CONTINUE: resume(0); break;
    case M_BOTS:     quick_game(); break;
    case M_NEW:      new_game(); break;
    case M_HOST:     lan_host_flow(); break;
    case M_JOIN:     lan_join_flow(NULL); break;
    case M_LOAD:     load_game(); break;
    case M_HELP:     page_help(); break;
    case M_STATS:    page_stats(); break;
    case M_SETTINGS: page_settings(); break;
    default:         return 0;
    }
    return 1;
}

static int has_autosave(void)
{
    SaveGame save;
    return save_read(0, &save) == 0;
}

static void main_menu(void)
{
    Form f;
    int can_continue = has_autosave();
    memset(&f, 0, sizeof f);
    while (!app.quit) {
        Key k;
        Row *sel;
        menu_rows(&f, can_continue);
        draw_menu(&f);
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC) {
            if (app_confirm("Quit", "Leave CLudo?", "Quit", "Stay"))
                return;
            continue;
        }
        if (form_key(&f, &k) != FORM_PRESS)
            continue;
        sel = form_selected(&f);
        if (!sel || !open_item(sel->id))
            return;
        can_continue = has_autosave();
        f.sel = 0;
    }
}

/* ---- command line ------------------------------------------------------- */

static void usage(void)
{
    puts("CLudo " CLUDO_VERSION " - Ludo for the terminal\n"
         "\n"
         "Usage: cludo [options]\n"
         "\n"
         "  --host             open a room for players on the same Wi-Fi\n"
         "  --join ADDRESS     join a room, for example 192.168.1.20\n"
         "  --name NAME        your name, up to 16 characters\n"
         "  --theme NAME       colour theme, see --themes\n"
         "  --themes           list the colour themes\n"
         "  --color MODE       mono, 16, 256 or true (default: detected)\n"
         "  --ascii            use only plain ASCII characters\n"
         "  --seed NUMBER      repeatable dice for local games\n"
         "                     (options are not remembered, settings are)\n"
         "  --version, --help\n"
         "\n"
         "Settings, statistics and saves are kept in your user profile;\n"
         "set CLUDO_HOME to use another folder.");
}

static int find_theme(const char *name)
{
    int i;
    for (i = 0; i < theme_count(); i++) {
        const char *a = theme_get(i)->name, *b = name;
        while (*a && (*a | 32) == (*b | 32)) {
            a++;
            b++;
        }
        if (!*a && !*b)
            return i;
    }
    return -1;
}

static int find_depth(const char *name)
{
    static const char *const names[] = {"mono", "16", "256", "true"};
    int i;
    for (i = 0; i < 4; i++)
        if (strcmp(name, names[i]) == 0)
            return i;
    return -1;
}

static int bad_usage(const char *what, const char *arg)
{
    fprintf(stderr, "cludo: %s: %s\nTry: cludo --help\n", what, arg);
    return 2;
}

/* -1 = continue, otherwise the exit code. */
static int parse_args(int argc, char **argv, Options *o)
{
    int i, t;
    memset(o, 0, sizeof *o);
    for (i = 1; i < argc; i++) {
        const char *a = argv[i], **text = NULL;
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            usage();
            return 0;
        }
        if (!strcmp(a, "--version")) {
            puts("CLudo " CLUDO_VERSION);
            return 0;
        }
        if (!strcmp(a, "--themes")) {
            for (t = 0; t < theme_count(); t++)
                puts(theme_get(t)->name);
            return 0;
        }
        if (!strcmp(a, "--host")) {
            o->host = 1;
            continue;
        }
        if (!strcmp(a, "--ascii")) {
            o->ascii = 1;
            continue;
        }
        if (!strcmp(a, "--join"))
            text = &o->join;
        else if (!strcmp(a, "--name"))
            text = &o->name;
        else if (!strcmp(a, "--theme"))
            text = &o->theme;
        else if (!strcmp(a, "--color"))
            text = &o->color;
        else if (strcmp(a, "--seed") != 0)
            return bad_usage("unknown option", a);
        if (++i >= argc)
            return bad_usage("missing value for", a);
        if (text)
            *text = argv[i];
        else
            app.seed = strtoull(argv[i], NULL, 10);
    }
    if (o->theme && find_theme(o->theme) < 0)
        return bad_usage("unknown theme", o->theme);
    if (o->color && find_depth(o->color) < 0)
        return bad_usage("unknown colour mode", o->color);
    return -1;
}

int main(int argc, char **argv)
{
    Options o;
    int code = parse_args(argc, argv, &o);
    if (code >= 0)
        return code;

    app.cfg_locked = config_load(&app.cfg) != 0;
    app.file = app.cfg;
    stats_load(&app.stats);
    if (o.name) {
        char name[128];
        plat_argument(name, sizeof name, o.name);
        text_clean(app.cfg.name, sizeof app.cfg.name, name);
    }
    if (!app.cfg.name[0])
        text_copy(app.cfg.name, sizeof app.cfg.name, "Player");
    if (o.theme)
        app.cfg.theme = (uint8_t)find_theme(o.theme);
    if (o.ascii)
        app.cfg.ascii = 1;
    app.given = app.cfg;

    if (app_start() != 0) {
        fputs("cludo: this needs an interactive terminal.\n"
              "On Windows, start it from Windows Terminal, PowerShell or cmd "
              "instead of Git Bash.\n", stderr);
        return 1;
    }
    if (o.color)
        scr_set_depth((ColorDepth)find_depth(o.color));
    if (o.host)
        lan_host_flow();
    else if (o.join)
        lan_join_flow(o.join);
    main_menu();
    app_stop();
    return 0;
}
