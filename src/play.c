/* play.c - the game screen: board, dice, players, log and animation.
 *
 * The match may run ahead of what is on screen. This file plays its events
 * back one at a time; `shown` is the state the player currently sees.
 */
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "app.h"
#include "board.h"
#include "text.h"

#define LOG_MAX 48
#define SIDE_MIN 33
#define SIDE_MAX 54

typedef enum {
    AN_IDLE,
    AN_ROLL,    /* die tumbling                      */
    AN_SHOW,    /* result visible, nothing else yet  */
    AN_WALK,    /* token stepping along its path     */
    AN_CAPTURE  /* captured tokens running back home */
} AnimKind;

typedef struct {
    int seat; /* -1 = no colour marker */
    int chat;
    char text[LAN_CHAT_CAP + 2 * NAME_CAP + 4];
} LogLine;

typedef struct {
    Match *m;
    LudoGame shown;
    BoardView view;

    AnimKind anim;
    uint64_t anim_start;
    unsigned anim_ms;
    MatchEvent event;
    int8_t path[LUDO_HOME + 2];
    int path_len;

    int die, die_seat;       /* last roll on display, 0 = none          */
    int select;              /* token the player is about to move       */
    uint64_t idle_at;        /* when the player could last start to act */
    int paused;              /* a dialog is open in a local game        */
    int save_failed;         /* said so already                         */

    LogLine log[LOG_MAX];
    int log_count;

    int typing;
    TextField chat;

    Rect die_rect;
} Play;

/* ---- timing ----------------------------------------------------------- */

static unsigned scaled(unsigned ms)
{
    static const unsigned percent[] = {160, 100, 45, 0};
    return ms * percent[app.cfg.speed & 3] / 100;
}

static void start_anim(Play *p, AnimKind kind, unsigned ms)
{
    p->anim = kind;
    p->anim_start = app.now;
    p->anim_ms = ms;
}

/* ---- log -------------------------------------------------------------- */

static void log_add(Play *p, int seat, int chat, const char *text)
{
    LogLine *l;
    if (p->log_count == LOG_MAX) {
        memmove(p->log, p->log + 1, (LOG_MAX - 1) * sizeof p->log[0]);
        p->log_count--;
    }
    l = &p->log[p->log_count++];
    l->seat = seat;
    l->chat = chat;
    text_copy(l->text, sizeof l->text, text);
}

static const char *name_of(const Play *p, int seat)
{
    return match_seat(p->m, seat)->name;
}

static const char *place_name(int rank)
{
    static const char *const names[] = {"-", "1st", "2nd", "3rd", "4th"};
    return names[rank >= 0 && rank <= 4 ? rank : 0];
}

static void log_roll(Play *p, const LudoEvent *ev)
{
    char line[96];
    const char *extra = "";
    if (ev->flags & LUDO_EV_VOID)
        extra = ": third 6 in a row, turn over";
    else if (ev->flags & LUDO_EV_NO_MOVE)
        extra = ", no move";
    snprintf(line, sizeof line, "%s rolled %d%s", name_of(p, ev->seat),
             ev->die, extra);
    log_add(p, ev->seat, 0, line);
}

static void log_move(Play *p, const LudoEvent *ev, const LudoGame *after)
{
    char line[96];
    const char *who = name_of(p, ev->seat);
    if (ev->flags & LUDO_EV_CAPTURE) {
        snprintf(line, sizeof line, "%s captured %s%s", who,
                 name_of(p, ev->cap_color[0]),
                 ev->cap_count > 1 ? " and more!" : "!");
        log_add(p, ev->seat, 0, line);
    }
    if (ev->flags & LUDO_EV_HOME) {
        snprintf(line, sizeof line, "%s brought a token home (%d of %d)", who,
                 ludo_home_count(after, ev->color),
                 after->rules.tokens_to_win);
        log_add(p, ev->seat, 0, line);
    }
    if (ev->flags & LUDO_EV_FINISHED) {
        snprintf(line, sizeof line, "%s finished %s", name_of(p, ev->color),
                 place_name(after->rank[ev->color]));
        log_add(p, ev->color, 0, line);
    }
}

/* ---- playing events back ---------------------------------------------- */

static void show_positions(Play *p)
{
    memcpy(p->view.pos, p->shown.pos, sizeof p->view.pos);
    p->view.moving_color = p->view.moving_token = -1;
    p->view.flash_track = -1;
}

static void autosave(Play *p)
{
    SaveGame save;
    int failed;
    if (match_is_lan(p->m))
        return;
    if (match_save(p->m, &save) == 0)
        failed = save_write(0, &save) != 0;
    else /* finished: nothing left to continue */
        failed = save_delete(0) != 0;
    if (failed && !p->save_failed)
        app_toast("This game cannot be saved automatically");
    p->save_failed = failed;
}

static void finish_event(Play *p)
{
    const LudoEvent *ev = &p->event.ev;
    p->shown = p->event.after;
    p->anim = AN_IDLE;
    p->idle_at = app.now;
    p->select = -1;
    show_positions(p);
    if (ev->flags & (LUDO_EV_NEXT | LUDO_EV_OVER))
        autosave(p);
}

/* A state that did not come from an animation may be waiting for a move. */
static void show_pending_die(Play *p)
{
    p->die = p->shown.die;
    p->die_seat = p->shown.turn;
}

static void begin_walk(Play *p)
{
    const LudoEvent *ev = &p->event.ev;
    int pos = ev->from;
    p->path_len = 0;
    p->path[p->path_len++] = ev->from;
    while (pos != ev->to && p->path_len < (int)sizeof p->path) {
        pos = ludo_next_pos(&p->shown, ev->color, pos);
        p->path[p->path_len++] = (int8_t)pos;
    }
    p->view.moving_color = ev->color;
    p->view.moving_token = ev->token;
    start_anim(p, AN_WALK, scaled((unsigned)(p->path_len - 1) * 95 + 60));
}

static void begin_event(Play *p)
{
    const LudoEvent *ev = &p->event.ev;
    if (p->event.type == MATCH_SYNC) {
        finish_event(p);
        show_pending_die(p);
    } else if (p->event.type == MATCH_ROLL) {
        p->die_seat = ev->seat;
        start_anim(p, AN_ROLL, scaled(620));
    } else {
        begin_walk(p);
    }
}

static void after_roll(Play *p)
{
    const LudoEvent *ev = &p->event.ev;
    int lost = (ev->flags & (LUDO_EV_NO_MOVE | LUDO_EV_VOID)) != 0;
    p->die = ev->die;
    log_roll(p, ev);
    /* A roll that leads nowhere stays visible even at instant speed. */
    start_anim(p, AN_SHOW, lost ? 250 + scaled(650) : scaled(160));
}

static void after_walk(Play *p)
{
    const LudoEvent *ev = &p->event.ev;
    p->view.pos[ev->color][ev->token] = ev->to;
    log_move(p, ev, &p->event.after);
    if (ev->flags & (LUDO_EV_CAPTURE | LUDO_EV_HOME | LUDO_EV_FINISHED))
        app_bell();
    if (ev->cap_count) {
        p->view.flash_track = ludo_track_index(ev->color, ev->to);
        start_anim(p, AN_CAPTURE, scaled(650));
    } else {
        finish_event(p);
    }
}

static void step_walk(Play *p, uint64_t elapsed)
{
    const LudoEvent *ev = &p->event.ev;
    int i = p->anim_ms ? (int)(elapsed * (uint64_t)p->path_len / p->anim_ms)
                       : p->path_len - 1;
    if (i > p->path_len - 1)
        i = p->path_len - 1;
    p->view.pos[ev->color][ev->token] = p->path[i];
}

/* Captured tokens rush backwards along the way they came. */
static void step_capture(Play *p, uint64_t elapsed)
{
    const LudoEvent *ev = &p->event.ev;
    int i;
    for (i = 0; i < ev->cap_count; i++) {
        int from = ev->cap_from[i];
        int back = (int)(elapsed * (uint64_t)(from + 1) / (p->anim_ms + 1));
        p->view.pos[ev->cap_color[i]][ev->cap_token[i]] = (int8_t)(from - back);
    }
}

static void run_anim(Play *p)
{
    uint64_t elapsed = app.now - p->anim_start;
    int done = elapsed >= p->anim_ms;
    switch (p->anim) {
    case AN_IDLE:
        break;
    case AN_ROLL:
        if (done)
            after_roll(p);
        break;
    case AN_SHOW:
        if (done)
            finish_event(p);
        break;
    case AN_WALK:
        if (done)
            after_walk(p);
        else
            step_walk(p, elapsed);
        break;
    case AN_CAPTURE:
        if (done)
            finish_event(p);
        else
            step_capture(p, elapsed);
        break;
    }
}

/* ---- the player's own turn -------------------------------------------- */

/* The seat that may act now, once the screen has caught up. */
static int actor(const Play *p)
{
    return p->anim == AN_IDLE && !p->paused ? match_actor(p->m) : -1;
}

static unsigned choices(const Play *p)
{
    return actor(p) >= 0 ? ludo_legal(&p->shown) : 0;
}

/* The only sensible token when all choices lead to the same move, else -1. */
static int forced_choice(const Play *p, unsigned mask)
{
    int color = ludo_mover(&p->shown), first = -1, i;
    for (i = 0; i < LUDO_TOKENS; i++) {
        if (!(mask >> i & 1u))
            continue;
        if (first >= 0 &&
            p->shown.pos[color][i] != p->shown.pos[color][first])
            return -1;
        if (first < 0)
            first = i;
    }
    return first;
}

static void select_step(Play *p, int dir)
{
    unsigned mask = choices(p);
    int i;
    if (!mask)
        return;
    if (p->select < 0)
        p->select = dir > 0 ? LUDO_TOKENS - 1 : 0;
    for (i = 0; i < LUDO_TOKENS; i++) {
        p->select = (p->select + dir + LUDO_TOKENS) % LUDO_TOKENS;
        if (mask >> p->select & 1u)
            return;
    }
}

static void act_roll(Play *p)
{
    if (actor(p) >= 0 && p->shown.phase == LUDO_PH_ROLL)
        match_roll(p->m, app.now);
}

static void act_move(Play *p, int token)
{
    if (token >= 0 && (choices(p) >> token & 1u))
        match_move(p->m, token, app.now);
}

/* Keep a valid token selected and do what the settings automate. */
static void assist(Play *p)
{
    unsigned mask = choices(p);
    uint64_t waited = app.now - p->idle_at;
    int only;
    if (actor(p) < 0)
        return;
    if (p->shown.phase == LUDO_PH_ROLL) {
        if (app.cfg.auto_roll && waited >= scaled(450))
            act_roll(p);
        return;
    }
    if (p->select < 0 || !(mask >> p->select & 1u)) {
        p->select = -1;
        select_step(p, 1);
    }
    only = forced_choice(p, mask);
    if (only >= 0 && app.cfg.auto_move && waited >= scaled(260))
        act_move(p, only);
}

static void hint(Play *p)
{
    char why[64], line[96];
    int token;
    if (!choices(p)) {
        app_toast(actor(p) >= 0 ? "Roll the dice first" : "Wait for your turn");
        return;
    }
    token = ai_hint(&p->shown, why, sizeof why);
    if (token < 0)
        return;
    p->select = token;
    snprintf(line, sizeof line, "Hint: token %d %s", token + 1, why);
    app_toast(line);
}

/* ---- one tick --------------------------------------------------------- */

static void read_notices(Play *p)
{
    Notice n;
    while (match_notice(p->m, &n)) {
        char line[sizeof p->log[0].text];
        if (n.type == NOTICE_CHAT) {
            snprintf(line, sizeof line, "%s: %s", name_of(p, n.seat), n.text);
            log_add(p, n.seat, 1, line);
        } else {
            log_add(p, n.seat, 0, n.text);
        }
    }
}

static void tick(Play *p)
{
    if (p->paused) /* local games simply stand still */
        return;
    match_set_pace(p->m, 40 + scaled(500));
    match_update(p->m, app.now, p->anim == AN_IDLE);
    read_notices(p);
    run_anim(p);
    if (p->anim == AN_IDLE && match_event(p->m, &p->event)) {
        begin_event(p);
        run_anim(p);
    }
    assist(p);
}

/* ---- drawing ---------------------------------------------------------- */

typedef struct {
    BoardSize size;
    int board_x, board_y;
    Rect players, dice, log, keys;
} Layout;

static Layout layout(void)
{
    Layout l;
    int w = scr_width(), h = scr_height(), bw, bh, side, total, x, y;

    l.size = BOARD_LARGE;
    for (;;) {
        board_dims(l.size, &bw, &bh);
        if (l.size == BOARD_SMALL || (w >= bw + 1 + SIDE_MIN && h >= bh))
            break;
        l.size = (BoardSize)(l.size - 1);
    }
    side = w - bw - 1;
    if (side > SIDE_MAX)
        side = SIDE_MAX;
    total = bw + 1 + side;
    x = (w - total) / 2;
    y = (h - (l.size == BOARD_SMALL ? APP_MIN_H : bh)) / 2;
    l.board_x = x;
    l.board_y = y;
    l.players = (Rect){x + bw + 1, y, side, 10};
    l.dice = (Rect){x + bw + 1, y + 10, side, 8};
    if (l.size == BOARD_SMALL) { /* the log fits below the small board */
        l.log = (Rect){x, y + bh, bw, APP_MIN_H - bh};
        l.keys = (Rect){x + bw + 1, y + 18, side, APP_MIN_H - 18};
    } else {
        l.log = (Rect){x + bw + 1, y + 18, side, bh - 18 - 3};
        l.keys = (Rect){x + bw + 1, y + bh - 3, side, 3};
    }
    return l;
}

static const char *seat_tag(const Play *p, int seat)
{
    const Seat *s = match_seat(p->m, seat);
    if (s->kind == SEAT_BOT)
        return s->level == AI_EASY ? "easy bot"
               : s->level == AI_HARD ? "hard bot" : "bot";
    if (s->kind == SEAT_REMOTE && !s->online)
        return "offline";
    if (match_is_lan(p->m))
        return match_is_mine(p->m, seat) ? "you" : "Wi-Fi";
    return "";
}

static void draw_player(const Play *p, Rect in, int y, int seat)
{
    const Theme *t = app.t;
    const LudoGame *g = &p->shown;
    int on_turn = g->turn == seat && g->phase != LUDO_PH_OVER;
    int home = ludo_home_count(g, seat), i, right = in.x + in.w;
    Color bg = on_turn ? col_mix(t->panel, t->seat[seat], 26) : t->panel;

    scr_fill(in.x, y, in.w, 2, bg);
    scr_text(in.x, y, t->seat[seat], bg, 0, "▌");
    scr_text(in.x, y + 1, t->seat[seat], bg, 0, "▌");
    if (on_turn && app.now / 400 % 2)
        scr_text(in.x + 1, y, t->accent, bg, ATTR_BOLD, "►");
    ui_fit(in.x + 3, y, 17, t->seat_light[seat], bg, ATTR_BOLD,
           name_of(p, seat));
    if (g->rank[seat])
        ui_right(right - 1, y, t->warn, bg, ATTR_BOLD,
                 place_name(g->rank[seat]));
    else
        ui_right(right - 1, y, t->dim, bg, 0, seat_tag(p, seat));
    ui_bar(in.x + 3, y + 1, in.w - 15, ludo_progress(g, seat), t->seat[seat],
           col_mix(bg, t->edge, 35));
    /* One dot for every token that has to get home. */
    for (i = 0; i < g->rules.tokens_to_win; i++)
        scr_text(right - 1 - (g->rules.tokens_to_win - i) * 2, y + 1,
                 i < home ? t->seat_light[seat] : t->edge, bg, 0,
                 i < home ? "●" : "○");
}

static void draw_players(const Play *p, Rect r)
{
    char title[40];
    Rect in = {r.x + 1, r.y + 1, r.w - 2, r.h - 2};
    int i, y = in.y;
    snprintf(title, sizeof title, "Turn %u", (unsigned)p->shown.turn_no);
    ui_box(app.t, r, title, app.t->edge);
    for (i = 0; i < LUDO_SEATS; i++)
        if (p->shown.seated[i]) {
            draw_player(p, in, y, i);
            y += 2;
        }
}

/* What the panel beside the die says, and in which colour. */
static void turn_text(const Play *p, char *head, char *body, int cap)
{
    const LudoGame *g = &p->shown;
    int seat = g->turn;
    int me = p->anim == AN_IDLE ? match_actor(p->m) : -1; /* also if paused */
    head[0] = body[0] = '\0';
    if (match_link(p->m) == LINK_RETRY) {
        snprintf(head, (size_t)cap, "Connection lost");
        snprintf(body, (size_t)cap, "Reconnecting...");
        return;
    }
    if (p->anim == AN_ROLL || p->anim == AN_SHOW)
        seat = p->event.ev.seat;
    snprintf(head, (size_t)cap, "%s", name_of(p, seat));
    if (p->anim == AN_ROLL)
        snprintf(body, (size_t)cap, "rolling...");
    else if (p->anim == AN_SHOW && (p->event.ev.flags & LUDO_EV_VOID))
        snprintf(body, (size_t)cap, "Third 6! Turn over.");
    else if (p->anim == AN_SHOW && (p->event.ev.flags & LUDO_EV_NO_MOVE))
        snprintf(body, (size_t)cap, "No move possible.");
    else if (p->anim != AN_IDLE)
        snprintf(body, (size_t)cap, "moving...");
    else if (me >= 0 && g->phase == LUDO_PH_ROLL)
        snprintf(body, (size_t)cap, "%s", g->sixes || g->die
                 ? "Roll again: SPACE" : "Press SPACE to roll");
    else if (me >= 0 && ludo_mover(g) != seat)
        snprintf(body, (size_t)cap, "Move for %s",
                 name_of(p, ludo_mover(g)));
    else if (me >= 0)
        snprintf(body, (size_t)cap, "Choose a token");
    else if (g->phase != LUDO_PH_OVER)
        snprintf(body, (size_t)cap, "%s", g->phase == LUDO_PH_ROLL
                 ? "is about to roll" : "is thinking...");
}

static int tumbling_face(const Play *p)
{
    /* Changes quickly at first, then settles. Not related to the result. */
    uint64_t e = app.now - p->anim_start;
    uint64_t k = e < p->anim_ms / 2 ? e / 55 : e / 110 + 7;
    return (int)((k * 7 + p->anim_start) % 6) + 1;
}

static void draw_clock(const Play *p, int x, int y, int w)
{
    int left = match_seconds_left(p->m, app.now);
    char text[24];
    if (left < 0)
        return;
    snprintf(text, sizeof text, "%d s left", left);
    ui_fit(x, y, w, left <= 5 ? app.t->bad : app.t->dim, app.t->panel,
           left <= 5 ? ATTR_BOLD : 0, text);
}

static void draw_dice(Play *p, Rect r)
{
    const Theme *t = app.t;
    char head[LAN_CHAT_CAP], body[LAN_CHAT_CAP];
    int seat = p->anim == AN_IDLE ? p->shown.turn : p->event.ev.seat;
    int ready = actor(p) >= 0 && p->shown.phase == LUDO_PH_ROLL;
    int face = p->anim == AN_ROLL ? tumbling_face(p) : p->die;
    int x = r.x + 13, w = r.w - 14;
    /* The die wears the colour of whoever rolled what it shows. */
    int owner = ready || p->anim == AN_ROLL ? seat : p->die_seat;
    Color body_color = p->die || ready || p->anim == AN_ROLL
        ? col_mix(t->die_face, t->seat[owner],
                  ready ? (app.now / 300 % 2 ? 45 : 20) : 30)
        : t->die_face;

    ui_box(t, r, "Dice", ready ? t->accent : t->seat[seat]);
    p->die_rect = (Rect){r.x + 2, r.y + 1, 9, 5};
    if (ready)
        face = 0;
    ui_die(t, r.x + 2, r.y + 1, face, 1, body_color);
    if (ready) { /* invite a click on the blank die */
        Rect d = p->die_rect;
        ui_center(d, d.y + 2, t->die_pip, COL_KEEP, ATTR_BOLD, "ROLL");
    }
    turn_text(p, head, body, sizeof head);
    ui_fit(x, r.y + 2, w, t->seat_light[seat], t->panel, ATTR_BOLD, head);
    ui_wrap(x, r.y + 3, w, 2, ready ? t->accent : t->text, t->panel, 0, body);
    draw_clock(p, x, r.y + 5, w);
}

static int log_height(const LogLine *l, int w)
{
    /* Wrapping far above the screen measures without drawing. */
    return ui_wrap(0, -1000, w, 6, 0, 0, 0, l->text);
}

static void draw_log(const Play *p, Rect r)
{
    const Theme *t = app.t;
    Rect in = {r.x + 1, r.y + 1, r.w - 2, r.h - 2};
    int y = in.y + in.h, i, w = in.w - 3;
    if (r.h < 3)
        return;
    ui_box(t, r, match_is_lan(p->m) ? "Log and chat" : "Log", t->edge);
    for (i = p->log_count - 1; i >= 0 && y > in.y; i--) {
        const LogLine *l = &p->log[i];
        int h = log_height(l, w), newest = i == p->log_count - 1;
        y -= h;
        if (y < in.y)
            break;
        scr_text(in.x + 1, y, l->seat < 0 ? t->dim : t->seat[l->seat],
                 t->panel, 0, l->chat ? "»" : "●");
        ui_wrap(in.x + 3, y, w, h, l->chat || newest ? t->text : t->dim,
                t->panel, 0, l->text);
    }
}

static void draw_keys(const Play *p, Rect r)
{
    const Theme *t = app.t;
    int x = r.x, y = r.y, moving = choices(p) != 0;
    if (p->typing) {
        ui_box(t, (Rect){r.x, r.y, r.w, 3}, "Say something", t->accent);
        field_draw(t, &p->chat, r.x + 1, r.y + 1, r.w - 2, 1, app.now);
        return;
    }
    y += r.h > 3;
    if (moving) {
        x = ui_key(t, x, y, "1-4", "move");
        x = ui_key(t, x, y, "←→", "pick");
        ui_key(t, x, y, "H", "hint");
    } else {
        x = ui_key(t, x, y, "Space", "roll");
        x = ui_key(t, x, y, "H", "hint");
    }
    x = ui_key(t, r.x, y + 1, "Esc", "menu");
    x = ui_key(t, x, y + 1, "F", "speed");
    ui_key(t, x, y + 1, "C", "theme");
    if (match_is_lan(p->m))
        ui_key(t, r.x, y + 2, "T", "chat");
}

static void draw_board(Play *p, const Layout *l)
{
    BoardView *v = &p->view;
    unsigned mask = choices(p);
    v->size = l->size;
    v->x = l->board_x;
    v->y = l->board_y;
    v->rules = &p->shown.rules;
    memcpy(v->seated, p->shown.seated, sizeof v->seated);
    v->turn = p->shown.phase == LUDO_PH_OVER ? -1 : p->shown.turn;
    v->now_ms = app.now;
    v->pick_color = mask ? ludo_mover(&p->shown) : -1;
    v->pick_mask = mask;
    v->pick_sel = mask ? p->select : -1;
    v->ghost_pos = LUDO_YARD - 1;
    if (mask && p->select >= 0 && app.cfg.hints)
        v->ghost_pos = ludo_target(&p->shown, v->pick_color, p->select,
                                   p->shown.die);
    board_draw(v, app.t);
}

static void draw_play(Play *p)
{
    Layout l = layout();
    scr_clear(app.t->bg);
    draw_board(p, &l);
    draw_players(p, l.players);
    draw_dice(p, l.dice);
    draw_log(p, l.log);
    draw_keys(p, l.keys);
}

static void play_scene(void *ctx)
{
    Play *p = ctx;
    tick(p);
    draw_play(p);
}

/* ---- menu ------------------------------------------------------------- */

static void save_menu(Play *p)
{
    Form f;
    memset(&f, 0, sizeof f);
    while (!app.quit) {
        Key k;
        Rect in = app_dialog("Save game", 46, SAVE_SLOTS + 6);
        SaveGame save;
        int i;
        Row *sel;
        form_begin(&f);
        for (i = 1; i <= SAVE_SLOTS; i++) {
            Row *r = form_add(&f, ROW_ACTION, i, "Slot", NULL);
            if (save_read(i, &save) == 0)
                snprintf(r->value, sizeof r->value, "%d: turn %u, replace", i,
                         (unsigned)save.game.turn_no);
            else
                snprintf(r->value, sizeof r->value, "%d: empty", i);
        }
        in.y += 1;
        in.h = SAVE_SLOTS;
        form_draw(app.t, &f, in, 1);
        ui_key(app.t, in.x, in.y + SAVE_SLOTS + 1, "Esc", "back");
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            return;
        if (form_key(&f, &k) != FORM_PRESS || !(sel = form_selected(&f)))
            continue;
        if (match_save(p->m, &save) == 0 && save_write(sel->id, &save) == 0)
            app_toast("Game saved");
        else
            app_toast("The game could not be saved");
        return;
    }
}

/* 1 = leave the game. */
static int game_menu(Play *p)
{
    enum { RESUME = 1, SAVE, HELP, SETTINGS, LEAVE };
    Form f;
    int leave = 0, lan = match_is_lan(p->m);
    memset(&f, 0, sizeof f);
    p->paused = !lan;
    while (!app.quit && !leave) {
        Key k;
        Row *sel;
        Rect in = app_dialog(lan ? "Menu (the game goes on)" : "Paused", 40, 9);
        form_begin(&f);
        form_add(&f, ROW_ACTION, RESUME, "Back to the game", NULL);
        if (!lan)
            form_add(&f, ROW_ACTION, SAVE, "Save game", NULL);
        form_add(&f, ROW_ACTION, HELP, "How to play", NULL);
        form_add(&f, ROW_ACTION, SETTINGS, "Settings", NULL);
        form_add(&f, ROW_ACTION, LEAVE,
                 lan ? "Leave the game" : "Main menu", NULL);
        in.y += 1;
        in.h -= 2;
        form_draw(app.t, &f, in, 1);
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            break;
        if (form_key(&f, &k) != FORM_PRESS || !(sel = form_selected(&f)))
            continue;
        if (sel->id == RESUME)
            break;
        if (sel->id == SAVE)
            save_menu(p);
        else if (sel->id == HELP)
            page_help();
        else if (sel->id == SETTINGS)
            page_settings();
        else if (!lan)
            leave = 1; /* the autosave keeps the game for "Continue" */
        else
            leave = app_confirm("Leave the game",
                                match_is_host(p->m)
                                    ? "You are the host: the game ends for "
                                      "everybody."
                                    : "A bot will play for you. You cannot "
                                      "come back into this game.",
                                "Leave", "Stay");
    }
    if (leave && !lan)
        autosave(p);
    p->paused = 0;
    p->idle_at = app.now;
    return leave;
}

/* ---- input ------------------------------------------------------------ */

static void chat_key(Play *p, const Key *k)
{
    if (k->type == KEY_ESC) {
        p->typing = 0;
    } else if (k->type == KEY_ENTER) {
        char text[LAN_CHAT_CAP];
        if (text_clean(text, sizeof text, p->chat.buf))
            match_chat(p->m, text);
        p->typing = 0;
    } else {
        field_key(&p->chat, k);
    }
}

static void confirm_key(Play *p)
{
    if (p->shown.phase == LUDO_PH_ROLL)
        act_roll(p);
    else
        act_move(p, p->select);
}

static void next_theme(void)
{
    app.cfg.theme = (uint8_t)((app.cfg.theme + 1) % theme_count());
    app_apply_config();
    app_toast(app.t->name);
    app_save_config();
}

static void next_speed(void)
{
    static const char *const text[] = {"Speed: slow", "Speed: normal",
                                       "Speed: fast", "Speed: instant"};
    app.cfg.speed = (uint8_t)((app.cfg.speed + 1) % 4);
    app_toast(text[app.cfg.speed]);
    app_save_config();
}

static void char_key(Play *p, uint32_t ch)
{
    if (ch >= '1' && ch <= '4')
        act_move(p, (int)(ch - '1'));
    else if (ch == ' ')
        confirm_key(p);
    else if (ch == 'r' || ch == 'R')
        act_roll(p);
    else if (ch == 'h' || ch == 'H')
        hint(p);
    else if (ch == 'f' || ch == 'F')
        next_speed();
    else if (ch == 'c' || ch == 'C')
        next_theme();
    else if (ch == '?')
        page_help();
    else if ((ch == 't' || ch == 'T') && match_is_lan(p->m) &&
             !match_can_chat(p->m)) {
        app_toast("Take a seat of your own to chat");
    } else if ((ch == 't' || ch == 'T') && match_is_lan(p->m)) {
        p->typing = 1;
        field_init(&p->chat, LAN_CHAT_CAP, "");
    }
}

static void click(Play *p, int x, int y)
{
    int token = board_hit(&p->view, x, y);
    if (rect_has(p->die_rect, x, y))
        act_roll(p);
    else if (token >= 0)
        act_move(p, token);
}

/* 1 = the player leaves. */
static int play_key(Play *p, const Key *k)
{
    int token;
    if (p->typing && k->type != KEY_CLICK && k->type != KEY_HOVER) {
        chat_key(p, k);
        return 0;
    }
    switch (k->type) {
    case KEY_ESC:   return game_menu(p);
    case KEY_ENTER: confirm_key(p); break;
    case KEY_CHAR:  char_key(p, k->ch); break;
    case KEY_CLICK: click(p, k->x, k->y); break;
    case KEY_HOVER:
        token = board_hit(&p->view, k->x, k->y);
        if (token >= 0)
            p->select = token;
        break;
    case KEY_LEFT:
    case KEY_UP:
    case KEY_BACKTAB: select_step(p, -1); break;
    case KEY_RIGHT:
    case KEY_DOWN:
    case KEY_TAB:   select_step(p, 1); break;
    default:        break;
    }
    return 0;
}

/* ---- end of the game --------------------------------------------------- */

static void record_stats(const Play *p)
{
    const LudoGame *g = &p->shown;
    Stats *s = &app.stats;
    Stats fresh;
    int i, mine = 0, me = -1, won;
    PlayMode mode;
    for (i = 0; i < LUDO_SEATS; i++)
        if (g->seated[i] && match_is_mine(p->m, i)) {
            mine++;
            if (me < 0)
                me = i;
        }
    if (me < 0)
        return;
    mode = match_is_lan(p->m) ? MODE_LAN : mine == 1 ? MODE_BOTS : MODE_LOCAL;
    /* Another copy of the game may have added to them in the meantime. */
    if (stats_load(&fresh) != 0) {
        app_toast("The statistics could not be updated");
        return;
    }
    *s = fresh;
    s->played[mode]++;
    /* With several people at one keyboard there is no single "you". */
    if (mode != MODE_LOCAL) {
        won = g->rank[me] == 1 || (g->rules.teams && g->rank[me] == 2);
        s->captures += g->stats[me].captures;
        s->losses += g->stats[me].losses;
        s->sixes += g->stats[me].sixes;
        s->rolls += g->stats[me].rolls;
        s->tokens_home += (uint32_t)ludo_home_count(g, me);
        s->won[mode] += (uint32_t)won;
        s->streak = won ? s->streak + 1 : 0;
        if (s->streak > s->best_streak)
            s->best_streak = s->streak;
        if (won && (!s->fastest_win || g->turn_no < s->fastest_win))
            s->fastest_win = g->turn_no;
    }
    if (stats_save(s) != 0)
        app_toast("The statistics could not be saved");
}

static void draw_result_row(const Play *p, Rect in, int y, int seat, int rank)
{
    static const Color medal[] = {RGB(255, 200, 60), RGB(196, 204, 214),
                                  RGB(205, 133, 73)};
    const Theme *t = app.t;
    const LudoSeatStats *s = &p->shown.stats[seat];
    Color bg = rank == 1 ? col_mix(t->panel, t->seat[seat], 28) : t->panel;
    Color mc = rank <= 3 ? medal[rank - 1] : t->edge;
    scr_fill(in.x, y, in.w, 1, bg);
    scr_textf(in.x + 1, y, col_on(mc), mc, ATTR_BOLD, " %d ", rank);
    scr_text(in.x + 5, y, t->seat[seat], bg, 0, "●");
    ui_fit(in.x + 7, y, 17, t->seat_light[seat], bg, ATTR_BOLD,
           name_of(p, seat));
    scr_textf(in.x + 25, y, t->text, bg, 0, "%8u %8u %8u %8u",
              (unsigned)s->captures, (unsigned)s->losses, (unsigned)s->sixes,
              (unsigned)s->steps);
}

static void result_title(const Play *p, char *out, int cap)
{
    const LudoGame *g = &p->shown;
    int i, first = 0, second = 0;
    for (i = 0; i < LUDO_SEATS; i++) {
        if (g->rank[i] == 1)
            first = i;
        if (g->rank[i] == 2)
            second = i;
    }
    if (g->rules.teams)
        snprintf(out, (size_t)cap, "★  %s and %s win!  ★", name_of(p, first),
                 name_of(p, second));
    else
        snprintf(out, (size_t)cap, "★  %s wins!  ★", name_of(p, first));
}

static void link_is_dead(const Play *p)
{
    char why[LAN_CHAT_CAP];
    text_copy(why, sizeof why, match_link_text(p->m));
    app_set_scene(NULL, NULL);
    app_message("The game is over", why);
}

static PlayResult show_results(Play *p)
{
    const Theme *t;
    int lan = match_is_lan(p->m), host = match_is_host(p->m);
    uint64_t ended_at = 0; /* when the host went back to the lobby */
    char title[96];
    while (!app.quit) {
        Key k;
        Rect screen = {0, 0, scr_width(), scr_height()};
        Rect r = rect_center(66, 14), in;
        int rank, i, x;

        play_scene(p);
        t = app.t;
        scr_dim_all(35);
        ui_confetti(t, screen, app.now);
        ui_shadow(t, r);
        ui_box(t, r, "Result", t->accent);
        in = (Rect){r.x + 2, r.y + 1, r.w - 4, r.h - 2};
        result_title(p, title, sizeof title);
        ui_center(in, in.y + 1, t->warn, t->panel, ATTR_BOLD, title);
        scr_textf(in.x + 25, in.y + 3, t->dim, t->panel, 0, "%8s %8s %8s %8s",
                  "captures", "lost", "sixes", "steps");
        for (rank = 1; rank <= LUDO_SEATS; rank++)
            for (i = 0; i < LUDO_SEATS; i++)
                if (p->shown.seated[i] && p->shown.rank[i] == rank)
                    draw_result_row(p, in, in.y + 3 + rank, i, rank);
        x = in.x + 1;
        if (!lan)
            x = ui_key(t, x, in.y + 10, "Enter", "play again");
        else if (host)
            x = ui_key(t, x, in.y + 10, "Enter", "back to the lobby");
        else if (ended_at)
            x = ui_key(t, x, in.y + 10, "Enter", "back to the lobby");
        else
            scr_text(x, in.y + 9, t->dim, t->panel, 0,
                     "Waiting for the host to open the lobby...");
        ui_key(t, x, in.y + 10, "Esc", lan ? "leave" : "main menu");

        if (match_link(p->m) == LINK_DEAD) {
            link_is_dead(p);
            return PLAY_LEAVE;
        }
        /* Leave guests some time to read the results. */
        if (match_link(p->m) == LINK_ENDED && !ended_at)
            ended_at = app.now;
        if (ended_at && (app.now - ended_at > 10000 ||
                         match_lobby_calls(p->m)))
            return PLAY_LOBBY;
        if (!app_step(&k))
            continue;
        if (k.type == KEY_ESC)
            return PLAY_LEAVE;
        if (k.type == KEY_ENTER && !lan)
            return PLAY_REMATCH;
        if (k.type == KEY_ENTER && (host || ended_at))
            return PLAY_LOBBY;
    }
    return PLAY_LEAVE;
}

PlayResult play_match(Match *m)
{
    static Play play; /* large, and only one game runs at a time */
    Play *p = &play;
    PlayResult result = PLAY_LEAVE;

    memset(p, 0, sizeof *p);
    p->m = m;
    p->shown = *match_game(m);
    p->select = -1;
    p->idle_at = app.now;
    board_view_init(&p->view);
    show_positions(p);
    show_pending_die(p);
    log_add(p, p->shown.turn, 0,
            p->shown.turn_no > 1 || p->shown.die || p->shown.sixes
                ? "The game goes on. Good luck!"
                : "The game begins. Good luck!");
    app_set_scene(play_scene, p);

    while (!app.quit) {
        Key k;
        play_scene(p);
        if (p->anim == AN_IDLE && p->shown.phase == LUDO_PH_OVER) {
            record_stats(p);
            result = show_results(p);
            break;
        }
        /* A finished game is still played back up to its results. */
        if (match_game(m)->phase != LUDO_PH_OVER) {
            if (match_link(m) == LINK_ENDED) {
                result = PLAY_LOBBY;
                break;
            }
            if (match_link(m) == LINK_DEAD) {
                link_is_dead(p);
                break;
            }
        }
        if (app_step(&k) && play_key(p, &k))
            break;
    }
    app_set_scene(NULL, NULL);
    return result;
}
