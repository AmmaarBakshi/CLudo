/* lobby.c - hosting, finding and joining games on the local network. */
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "app.h"
#include "text.h"

#define CHAT_LINES 32

typedef struct {
    int seat; /* -1 = system message */
    char text[LAN_CHAT_CAP + NAME_CAP + 4];
} ChatLine;

/* The room as seen by the host or by a guest. */
typedef struct {
    LanHost *host;
    LanClient *client;
    const char *address; /* guest: where we are connected */

    Form seats;
    char label[LUDO_SEATS][32];
    ChatLine chat[CHAT_LINES];
    int chat_count;
    int typing;
    TextField field;
    char addresses[3][16];
    int address_count;

    /* What the network reported; acted on by the room's main loop. */
    int started, closed;
    LudoGame game;
    char why[LAN_CHAT_CAP];
} Room;

static int lan_ready(void)
{
    static int state; /* 0 = untried, 1 = ok, -1 = failed */
    if (!state)
        state = lan_init() == 0 ? 1 : -1;
    if (state < 0)
        app_message("No network", "The network could not be started on this "
                                  "computer.");
    return state > 0;
}

static const Lobby *room_lobby(const Room *r)
{
    return r->host ? lan_host_lobby(r->host) : lan_client_lobby(r->client);
}

/* ---- chat ------------------------------------------------------------- */

static void chat_add(Room *r, int seat, const char *text)
{
    ChatLine *l;
    if (r->chat_count == CHAT_LINES) {
        memmove(r->chat, r->chat + 1, (CHAT_LINES - 1) * sizeof r->chat[0]);
        r->chat_count--;
    }
    l = &r->chat[r->chat_count++];
    l->seat = seat;
    if (seat >= 0)
        snprintf(l->text, sizeof l->text, "%s: %s",
                 room_lobby(r)->seat[seat].name, text);
    else
        text_copy(l->text, sizeof l->text, text);
}

static void chat_note(Room *r, int seat, const char *what)
{
    char line[LAN_CHAT_CAP];
    snprintf(line, sizeof line, "%s %s", room_lobby(r)->seat[seat].name, what);
    chat_add(r, -1, line);
}

static int host_voice(const Lobby *l)
{
    int i;
    for (i = 0; i < LUDO_SEATS; i++)
        if (l->seat[i].kind == SEAT_LOCAL)
            return i;
    return -1;
}

static void chat_send(Room *r)
{
    char text[LAN_CHAT_CAP];
    if (!text_clean(text, sizeof text, r->field.buf))
        return;
    if (r->host) {
        int seat = host_voice(room_lobby(r));
        if (seat < 0)
            return;
        lan_host_chat(r->host, seat, text);
        chat_add(r, seat, text);
    } else {
        lan_client_chat(r->client, text);
    }
}

/* ---- network events ---------------------------------------------------- */

static void poll_host(Room *r)
{
    LanEvent ev;
    lan_host_poll(r->host);
    while (lan_host_event(r->host, &ev)) {
        if (ev.type == LAN_JOINED) {
            chat_note(r, ev.seat, "joined");
            app_bell();
        } else if (ev.type == LAN_LEFT) {
            char line[LAN_CHAT_CAP + 16];
            snprintf(line, sizeof line, "%s left", ev.text);
            chat_add(r, -1, line);
        } else if (ev.type == LAN_CHAT) {
            chat_add(r, ev.seat, ev.text);
        }
    }
}

static void poll_client(Room *r)
{
    LanEvent ev;
    lan_client_poll(r->client);
    /* Once the game starts, further events belong to the match. */
    while (!r->started && !r->closed && lan_client_event(r->client, &ev)) {
        if (ev.type == LAN_START) {
            r->started = 1;
            r->game = ev.game;
        } else if (ev.type == LAN_CLOSED) {
            r->closed = 1;
            text_copy(r->why, sizeof r->why, ev.text);
        } else if (ev.type == LAN_CHAT) {
            chat_add(r, ev.seat, ev.text);
        }
    }
}

/* ---- drawing ---------------------------------------------------------- */

static void seat_status(const Room *r, int i, char *out, size_t cap)
{
    const Seat *s = &room_lobby(r)->seat[i];
    int me = r->client && lan_client_seat(r->client) == i;
    if (s->kind == SEAT_REMOTE)
        snprintf(out, cap, "%s%s", me ? "you, " : "",
                 s->ready ? "ready" : "not ready");
    else if (s->kind == SEAT_LOCAL)
        snprintf(out, cap, "%s", r->host ? "This device" : "host");
    else if (s->kind == SEAT_OPEN)
        snprintf(out, cap, "%s", r->host ? "Open to join" : "waiting...");
    else
        snprintf(out, cap, "%s", setup_seat_label(s, 1));
}

static void build_seats(Room *r)
{
    const Lobby *l = room_lobby(r);
    int i;
    form_begin(&r->seats);
    for (i = 0; i < LUDO_SEATS; i++) {
        const Seat *s = &l->seat[i];
        int fixed = !r->host || s->kind == SEAT_REMOTE;
        Row *row;
        snprintf(r->label[i], sizeof r->label[i], "%s",
                 s->name[0] ? s->name : ludo_color_name[i]);
        row = form_add(&r->seats, fixed ? ROW_ACTION : ROW_CHOICE, i + 1,
                       r->label[i], NULL);
        row->tinted = 1;
        row->tint = app.t->seat[i];
        seat_status(r, i, row->value, sizeof row->value);
    }
}

static void draw_join_info(const Room *r, Rect in)
{
    const Theme *t = app.t;
    const Lobby *l = room_lobby(r);
    char rules[160];
    int y = in.y, i;
    if (r->host) {
        scr_text(in.x, y++, t->dim, t->panel, 0, "On the same Wi-Fi, choose");
        scr_text(in.x, y++, t->text, t->panel, ATTR_BOLD, "Join a Wi-Fi game");
        scr_text(in.x, y++, t->dim, t->panel, 0, "or type this address:");
        for (i = 0; i < r->address_count && i < 2; i++)
            scr_textf(in.x, y++, t->accent, t->panel, ATTR_BOLD, "%s:%u",
                      r->addresses[i], (unsigned)lan_host_port(r->host));
        if (!r->address_count)
            scr_text(in.x, y++, t->bad, t->panel, 0, "No network found");
    } else {
        int ping = lan_client_ping_ms(r->client);
        scr_text(in.x, y++, t->dim, t->panel, 0, "Connected to");
        ui_fit(in.x, y++, in.w, t->accent, t->panel, ATTR_BOLD, r->address);
        if (ping >= 0)
            scr_textf(in.x, y++, t->dim, t->panel, 0, "%d ms away", ping);
    }
    rules_summary(&l->rules, rules, sizeof rules);
    ui_wrap(in.x, in.y + 6, in.w, 4, t->text, t->panel, 0, rules);
}

static void draw_chat(const Room *r, Rect box)
{
    const Theme *t = app.t;
    int y = box.y + box.h - 1, i, w = box.w - 5;
    ui_box(t, box, "Chat", r->typing ? t->accent : t->edge);
    if (!r->chat_count)
        scr_text(box.x + 2, box.y + 1, t->dim, t->panel, 0,
                 "Nobody has said anything yet.");
    for (i = r->chat_count - 1; i >= 0; i--) {
        const ChatLine *l = &r->chat[i];
        int h = ui_wrap(0, -1000, w, 4, 0, 0, 0, l->text);
        y -= h;
        if (y <= box.y)
            break;
        scr_text(box.x + 2, y, l->seat < 0 ? t->dim : t->seat[l->seat],
                 t->panel, 0, l->seat < 0 ? "·" : "»");
        ui_wrap(box.x + 4, y, w, h, l->seat < 0 ? t->dim : t->text, t->panel,
                0, l->text);
    }
}

static int my_ready(const Room *r)
{
    int seat = lan_client_seat(r->client);
    return seat >= 0 && room_lobby(r)->seat[seat].ready;
}

static void draw_room_keys(const Room *r, Rect all)
{
    const Theme *t = app.t;
    int x = all.x + 1, y = all.y + all.h - 1;
    scr_fill(all.x, y, all.w, 1, t->bg);
    if (r->typing) {
        field_draw(t, &r->field, x, y, all.w - 2, 1, app.now);
        return;
    }
    if (r->host) {
        x = ui_key(t, x, y, "S", "start");
        x = ui_key(t, x, y, "←→", "seat");
        x = ui_key(t, x, y, "B", "add bots");
        x = ui_key(t, x, y, "K", "remove");
    } else {
        x = ui_key(t, x, y, "R", my_ready(r) ? "not ready" : "ready");
    }
    x = ui_key(t, x, y, "T", "chat");
    ui_key(t, x, y, "Esc", r->host ? "close" : "leave");
}

static void room_scene(void *ctx)
{
    Room *r = ctx;
    Rect all = rect_center(78, 22), left, right, in;
    char title[LAN_ROOM_CAP + 8];

    if (r->host)
        poll_host(r);
    else
        poll_client(r);
    app_backdrop(NULL);
    snprintf(title, sizeof title, "Room: %s", room_lobby(r)->room);
    left = (Rect){all.x, all.y, 42, 12};
    right = (Rect){all.x + 43, all.y, 35, 12};
    ui_box(app.t, left, title, app.t->accent);
    ui_box(app.t, right, r->host ? "How to join" : "This room", app.t->edge);
    build_seats(r);
    in = (Rect){left.x + 1, left.y + 2, left.w - 2, LUDO_SEATS};
    form_draw(app.t, &r->seats, in, r->host != NULL);
    ui_wrap(left.x + 2, left.y + 8, left.w - 4, 2, app.t->dim, app.t->panel, 0,
            r->host ? "Start when everybody is here. Seats that are still "
                      "open stay empty."
                    : "The host starts the game when everybody is ready.");
    draw_join_info(r, (Rect){right.x + 2, right.y + 1, right.w - 4, 10});
    draw_chat(r, (Rect){all.x, all.y + 12, all.w, 8});
    draw_room_keys(r, all);
}

/* ---- shared input ------------------------------------------------------ */

/* 1 = the key went to the chat field or opened it. */
static int chat_key(Room *r, const Key *k)
{
    if (!r->typing) {
        if (k->type != KEY_CHAR || (k->ch != 't' && k->ch != 'T'))
            return 0;
        if (r->host && host_voice(room_lobby(r)) < 0) {
            app_toast("Take a seat of your own to chat");
            return 1;
        }
        r->typing = 1;
        field_init(&r->field, LAN_CHAT_CAP, "");
        return 1;
    }
    if (k->type == KEY_ENTER)
        chat_send(r);
    if (k->type == KEY_ENTER || k->type == KEY_ESC)
        r->typing = 0;
    else
        field_key(&r->field, k);
    return 1;
}

static uint32_t lower(const Key *k)
{
    if (k->type != KEY_CHAR)
        return 0;
    return k->ch >= 'A' && k->ch <= 'Z' ? k->ch + 32 : k->ch;
}

/* ---- host -------------------------------------------------------------- */

static void kick(Room *r, int seat)
{
    char text[80];
    const Seat *s = &room_lobby(r)->seat[seat];
    const Seat before = *s;
    if (s->kind != SEAT_REMOTE)
        return;
    snprintf(text, sizeof text, "Remove %s from the room?", s->name);
    /* While we ask, they may leave and somebody else may take the seat. */
    if (app_confirm("Remove player", text, "Remove", "Keep") &&
        s->kind == SEAT_REMOTE && strcmp(s->name, before.name) == 0)
        lan_host_kick(r->host, seat, "The host removed you from the room");
}

static void fill_with_bots(Room *r)
{
    Lobby *l = lan_host_lobby(r->host);
    int i;
    for (i = 0; i < LUDO_SEATS; i++)
        if (l->seat[i].kind == SEAT_OPEN) {
            l->seat[i].kind = SEAT_BOT;
            l->seat[i].level = AI_MEDIUM;
            text_copy(l->seat[i].name, NAME_CAP, bot_name(i));
        }
    lan_host_publish(r->host);
}

static int may_start(Room *r)
{
    const Lobby *l = room_lobby(r);
    const char *problem = setup_problem(l, 0);
    int i, waiting = 0;
    for (i = 0; i < LUDO_SEATS; i++)
        waiting += l->seat[i].kind == SEAT_REMOTE && !l->seat[i].ready;
    if (!problem && waiting) {
        if (!app_confirm("Not everybody is ready", "Start the game anyway?",
                         "Start", "Wait"))
            return 0;
        problem = setup_problem(l, 0); /* somebody may have left meanwhile */
    }
    if (problem)
        app_toast(problem);
    return !problem;
}

/* 1 = start the game, 0 = close the room. */
static int host_room(Room *r)
{
    app_set_scene(room_scene, r);
    while (!app.quit) {
        Key k;
        FormAction a;
        Row *sel;
        app_scene();
        if (!app_step(&k) || chat_key(r, &k))
            continue;
        if (k.type == KEY_ESC) {
            if (app_confirm("Close the room", "Everybody will be sent back.",
                            "Close", "Stay"))
                return 0;
            continue;
        }
        if (lower(&k) == 's') {
            if (may_start(r))
                return 1;
            continue;
        }
        if (lower(&k) == 'b')
            fill_with_bots(r);
        sel = form_selected(&r->seats);
        if (lower(&k) == 'k' && sel)
            kick(r, sel->id - 1);
        a = form_key(&r->seats, &k);
        sel = form_selected(&r->seats);
        if (a == FORM_NONE || !sel)
            continue;
        if (sel->kind == ROW_CHOICE) {
            setup_change_seat(lan_host_lobby(r->host), sel->id - 1, 1,
                              a == FORM_PREV ? -1 : 1);
            lan_host_publish(r->host);
        } else {
            kick(r, sel->id - 1);
        }
    }
    return 0;
}

static unsigned open_seats(const Lobby *l)
{
    unsigned mask = 0;
    int i;
    for (i = 0; i < LUDO_SEATS; i++)
        if (l->seat[i].kind == SEAT_OPEN)
            mask |= 1u << i;
    return mask;
}

/* Back to the lobby. Starting a game closed the seats nobody had taken; open
 * them again so that more people can join the next one. */
static void end_game(LanHost *host, unsigned were_open)
{
    Lobby *l = lan_host_lobby(host);
    int i;
    lan_host_end(host);
    for (i = 0; i < LUDO_SEATS; i++)
        if ((were_open >> i & 1u) && l->seat[i].kind == SEAT_CLOSED)
            l->seat[i].kind = SEAT_OPEN;
    lan_host_publish(host);
}

void lan_host_flow(void)
{
    static Room room;
    Lobby lobby;
    char err[LAN_CHAT_CAP];

    if (!lan_ready())
        return;
    setup_defaults(&lobby, 1);
    if (!setup_screen(&lobby, 1))
        return;
    memset(&room, 0, sizeof room);
    room.host = lan_host_open(&lobby, LAN_PORT, 1, err, sizeof err);
    if (!room.host) {
        app_message("The room could not be opened", err);
        return;
    }
    room.address_count = lan_local_addresses(room.addresses, 3);
    chat_add(&room, -1, "If nobody can join: allow CLudo in this computer's "
                        "firewall, for public networks too.");
    while (host_room(&room)) {
        unsigned were_open = open_seats(room_lobby(&room));
        Match *m = match_new_host(room.host);
        PlayResult result;
        if (!m)
            continue;
        result = play_match(m);
        match_free(m);
        if (result != PLAY_LOBBY)
            break;
        end_game(room.host, were_open);
    }
    app_set_scene(NULL, NULL);
    lan_host_close(room.host);
}

/* ---- guest -------------------------------------------------------------- */

/* Wait for the host's answer. 1 = we are in. */
static int wait_for_welcome(LanClient *c, const char *address)
{
    while (!app.quit) {
        Key k;
        LanEvent ev;
        Rect in = app_dialog("Joining", 50, 7);
        lan_client_poll(c);
        /* The room itself handles everything after the first lobby. */
        while (lan_client_event(c, &ev)) {
            if (ev.type == LAN_LOBBY)
                return 1;
            if (ev.type == LAN_CLOSED) {
                app_message("Could not join", ev.text);
                return 0;
            }
        }
        scr_textf(in.x, in.y + 1, app.t->text, app.t->panel, 0,
                  "Connecting%.*s", (int)(app.now / 350 % 4), "...");
        ui_fit(in.x, in.y + 2, in.w, app.t->accent, app.t->panel, ATTR_BOLD,
               address);
        ui_key(app.t, in.x, in.y + 4, "Esc", "cancel");
        if (app_step(&k) && k.type == KEY_ESC)
            return 0;
    }
    return 0;
}

/* 1 = the game started, 0 = we left or were disconnected. */
static int guest_room(Room *r)
{
    app_set_scene(room_scene, r);
    r->started = 0;
    while (!app.quit) {
        Key k;
        app_scene();
        if (r->started)
            return 1;
        if (r->closed) {
            app_set_scene(NULL, NULL);
            app_message("The room is closed", r->why);
            return 0;
        }
        if (!app_step(&k) || chat_key(r, &k))
            continue;
        if (lower(&k) == 'r' || k.type == KEY_ENTER)
            lan_client_ready(r->client, !my_ready(r));
        else if (k.type == KEY_ESC &&
                 app_confirm("Leave the room", "Give up your seat?", "Leave",
                             "Stay"))
            return 0;
    }
    return 0;
}

static void join_address(const char *address)
{
    static Room room;
    char err[LAN_CHAT_CAP];

    memset(&room, 0, sizeof room);
    room.address = address;
    room.client = lan_client_open(address, app.cfg.name, -1, NULL, err,
                                  sizeof err);
    if (!room.client) {
        app_message("Could not join", err);
        return;
    }
    if (wait_for_welcome(room.client, address)) {
        text_copy(app.cfg.last_address, sizeof app.cfg.last_address, address);
        app_save_config();
        while (guest_room(&room)) {
            Match *m = match_new_client(room.client, &room.game,
                                        app.cfg.name);
            PlayResult result;
            if (!m)
                break;
            result = play_match(m);
            room.client = match_release_client(m);
            match_free(m);
            if (result != PLAY_LOBBY || !room.client)
                break;
        }
    }
    app_set_scene(NULL, NULL);
    if (room.client)
        lan_client_close(room.client);
}

/* ---- list of games ------------------------------------------------------ */

enum { BROWSE_TYPE = 100, MAX_ROOMS = 8 };

static void browse_rows(Form *f, const LanRoom *rooms, int n)
{
    int i;
    Row *row;
    form_begin(f);
    for (i = 0; i < n; i++) {
        const LanRoom *r = &rooms[i];
        const char *state = !r->compatible ? "other version"
                            : r->playing ? "playing"
                            : r->players >= r->seats ? "full" : "open";
        row = form_add(f, ROW_ACTION, i + 1, r->room, NULL);
        row->tinted = 1;
        row->tint = strcmp(state, "open") == 0 ? app.t->good : app.t->bad;
        snprintf(row->value, sizeof row->value, "%s  %u/%u  %s", r->host,
                 (unsigned)r->players, (unsigned)r->seats, state);
    }
    if (n)
        form_add(f, ROW_GAP, 0, "", NULL);
    form_add(f, ROW_ACTION, BROWSE_TYPE, "Type an address...", NULL);
}

/* Rooms come and go while the list is open. The mark stays on its room; when
 * that one closes, it moves to a row that joins nobody. */
static void keep_mark(Form *f, uint32_t marked, const LanRoom *rooms, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (rooms[i].id == marked) {
            f->sel = i;
            return;
        }
    f->sel = f->count - 1;
}

/* 1 = address chosen. */
static int browse(char *address, int cap)
{
    LanScan *scan = lan_scan_open();
    Form f;
    LanRoom rooms[MAX_ROOMS];
    int chosen = 0;
    memset(&f, 0, sizeof f);
    while (!app.quit && !chosen) {
        uint32_t marked = 0;
        Key k;
        Row *sel;
        int n = 0, x;
        Rect in = app_dialog("Join a Wi-Fi game", 66, 17), list = in;
        sel = form_selected(&f);
        if (sel && sel->id <= MAX_ROOMS)
            marked = rooms[sel->id - 1].id;
        if (scan) {
            lan_scan_poll(scan);
            n = lan_scan_list(scan, rooms, MAX_ROOMS);
        }
        browse_rows(&f, rooms, n);
        if (marked)
            keep_mark(&f, marked, rooms, n);
        list.y += 2;
        list.h = MAX_ROOMS + 2;
        scr_textf(in.x, in.y, app.t->dim, app.t->panel, 0, "%s%.*s",
                  n ? "Games on this network" : "Looking for games",
                  (int)(app.now / 350 % 4), "...");
        form_draw(app.t, &f, list, 1);
        if (!n)
            ui_wrap(in.x, in.y + 5, in.w, 4, app.t->dim, app.t->panel, 0,
                    "Ask the host to choose \"Host a Wi-Fi game\". Both "
                    "devices must be on the same network. If nothing shows up, "
                    "type the address from the host's screen.");
        x = ui_key(app.t, in.x, in.y + 14, "Enter", "join");
        x = ui_key(app.t, x, in.y + 14, "A", "type an address");
        ui_key(app.t, x, in.y + 14, "Esc", "back");
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            break;
        if (lower(&k) == 'a')
            f.sel = f.count - 1;
        else if (form_key(&f, &k) != FORM_PRESS)
            continue;
        sel = form_selected(&f);
        if (sel && sel->id == BROWSE_TYPE) {
            text_copy(address, (size_t)cap, app.cfg.last_address);
            chosen = app_prompt("Type an address",
                                "Shown on the host's screen, such as "
                                "192.168.1.20", address, cap);
        } else if (sel) {
            text_copy(address, (size_t)cap, rooms[sel->id - 1].address);
            chosen = 1;
        }
    }
    if (scan)
        lan_scan_close(scan);
    return chosen;
}

void lan_join_flow(const char *given)
{
    char address[64];
    if (!lan_ready())
        return;
    if (given) {
        text_copy(address, sizeof address, given);
        join_address(address);
        return;
    }
    while (!app.quit && browse(address, sizeof address))
        join_address(address);
}
