/* match.c - one running game, wherever its players sit. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai.h"
#include "match.h"
#include "rng.h"
#include "text.h"

#define EVENT_MAX     32
#define NOTICE_MAX    32
#define HOST_BACKLOG  3     /* stop serving requests when the host's own
                               screen is this many events behind          */
#define GRACE_MS      2500  /* clients animate before they can answer      */
#define RESEND_MS     1500  /* ask again if the host never reacted         */
#define RETRY_GAP_MS  1500
#define RETRY_FOR_MS  45000

typedef enum { AT_LOCAL, AT_HOST, AT_CLIENT } MatchKind;
typedef enum { WANT_NOTHING, WANT_ROLL, WANT_MOVE } Want;

struct Match {
    MatchKind kind;
    LudoGame game;
    Seat seat[LUDO_SEATS]; /* local games; LAN games use the lobby */
    Rng rng;
    unsigned pace;

    MatchEvent event[EVENT_MAX];
    int event_head, event_count;
    Notice notice[NOTICE_MAX];
    int notice_head, notice_count;

    uint64_t idle_since;  /* 0 while the UI is busy */
    uint64_t acted_at;    /* when the current decision became due */

    /* host */
    LanHost *host;
    uint8_t want[LUDO_SEATS], want_token[LUDO_SEATS];

    /* client */
    LanClient *client;
    char address[64], name[NAME_CAP];
    uint8_t ticket[LAN_TICKET];
    int have_ticket;
    int my_seat;
    int awaiting_sync;
    uint64_t asked_at;    /* 0 = no request in flight */
    MatchLink link;
    char link_text[LAN_CHAT_CAP];
    uint64_t lost_at, retry_at;
};

/* ---- queues ----------------------------------------------------------- */

static void push_event(Match *m, MatchEventType type, const LudoEvent *ev)
{
    MatchEvent *e;
    if (m->event_count == EVENT_MAX) {
        /* The screen is hopelessly behind: skip ahead instead of losing order. */
        m->event_count = 0;
        type = MATCH_SYNC;
    }
    e = &m->event[(m->event_head + m->event_count++) % EVENT_MAX];
    e->type = type;
    if (ev)
        e->ev = *ev;
    else
        memset(&e->ev, 0, sizeof e->ev);
    e->after = m->game;
}

int match_event(Match *m, MatchEvent *out)
{
    if (!m->event_count)
        return 0;
    *out = m->event[m->event_head];
    m->event_head = (m->event_head + 1) % EVENT_MAX;
    m->event_count--;
    return 1;
}

static void push_notice(Match *m, NoticeType type, int seat, const char *text)
{
    Notice *n;
    if (m->notice_count == NOTICE_MAX) { /* drop the oldest */
        m->notice_head = (m->notice_head + 1) % NOTICE_MAX;
        m->notice_count--;
    }
    n = &m->notice[(m->notice_head + m->notice_count++) % NOTICE_MAX];
    n->type = type;
    n->seat = seat;
    text_copy(n->text, sizeof n->text, text);
}

int match_notice(Match *m, Notice *out)
{
    if (!m->notice_count)
        return 0;
    *out = m->notice[m->notice_head];
    m->notice_head = (m->notice_head + 1) % NOTICE_MAX;
    m->notice_count--;
    return 1;
}

static void info(Match *m, int seat, const char *what)
{
    char line[LAN_CHAT_CAP + NAME_CAP];
    snprintf(line, sizeof line, "%s %s", match_seat(m, seat)->name, what);
    push_notice(m, NOTICE_INFO, seat, line);
}

/* ---- creation --------------------------------------------------------- */

static Match *match_alloc(MatchKind kind, uint64_t seed)
{
    Match *m = calloc(1, sizeof *m);
    if (!m)
        return NULL;
    m->kind = kind;
    m->my_seat = -1;
    m->pace = 600;
    m->link = kind == AT_LOCAL ? LINK_NONE : LINK_OK;
    if (seed)
        rng_seed(&m->rng, seed);
    else
        rng_seed_os(&m->rng);
    return m;
}

static unsigned seated_mask(const Seat seat[LUDO_SEATS])
{
    unsigned mask = 0;
    int i;
    for (i = 0; i < LUDO_SEATS; i++)
        if (seat[i].kind != SEAT_CLOSED && seat[i].kind != SEAT_OPEN)
            mask |= 1u << i;
    return mask;
}

static int begin_game(Match *m, const Seat seat[LUDO_SEATS],
                      const LudoRules *rules, int first)
{
    if (first < 0)
        first = (int)rng_below(&m->rng, LUDO_SEATS);
    return ludo_init(&m->game, rules, seated_mask(seat), first);
}

Match *match_new_local(const Seat seat[LUDO_SEATS], const LudoRules *rules,
                       int first, uint64_t seed)
{
    Match *m = match_alloc(AT_LOCAL, seed);
    if (!m)
        return NULL;
    memcpy(m->seat, seat, sizeof m->seat);
    if (begin_game(m, seat, rules, first) != 0) {
        free(m);
        return NULL;
    }
    return m;
}

Match *match_new_resume(const SaveGame *save, uint64_t seed)
{
    Match *m = match_alloc(AT_LOCAL, seed);
    if (!m)
        return NULL;
    memcpy(m->seat, save->seat, sizeof m->seat);
    m->game = save->game;
    return m;
}

Match *match_new_host(LanHost *host)
{
    Lobby *lobby = lan_host_lobby(host);
    Match *m = match_alloc(AT_HOST, 0);
    int i;

    if (!m)
        return NULL;
    m->host = host;
    if (begin_game(m, lobby->seat, &lobby->rules, -1) != 0) {
        free(m);
        return NULL;
    }
    for (i = 0; i < LUDO_SEATS; i++)
        if (lobby->seat[i].kind == SEAT_OPEN)
            lobby->seat[i].kind = SEAT_CLOSED;
    lan_host_start(host, &m->game);
    return m;
}

static void adopt_client(Match *m, LanClient *client)
{
    m->client = client;
    m->my_seat = lan_client_seat(client);
    memcpy(m->ticket, lan_client_ticket(client), LAN_TICKET);
    m->have_ticket = 1;
}

static void remember_seats(Match *m)
{
    memcpy(m->seat, lan_client_lobby(m->client)->seat, sizeof m->seat);
}

Match *match_new_client(LanClient *client, const LudoGame *game,
                        const char *name)
{
    Match *m = match_alloc(AT_CLIENT, 0);
    if (!m)
        return NULL;
    adopt_client(m, client);
    remember_seats(m);
    m->game = *game;
    text_copy(m->address, sizeof m->address, lan_client_address(client));
    text_copy(m->name, sizeof m->name, name);
    return m;
}

LanClient *match_release_client(Match *m)
{
    LanClient *c = m->client;
    m->client = NULL;
    return c;
}

void match_free(Match *m)
{
    if (!m)
        return;
    if (m->client)
        lan_client_close(m->client);
    free(m);
}

void match_set_pace(Match *m, unsigned ms)
{
    m->pace = ms;
}

/* ---- queries ---------------------------------------------------------- */

const LudoGame *match_game(const Match *m)
{
    return &m->game;
}

const Seat *match_seat(const Match *m, int seat)
{
    if (m->kind == AT_HOST)
        return &lan_host_lobby(m->host)->seat[seat];
    if (m->kind == AT_CLIENT && m->client &&
        lan_client_state(m->client) == LAN_IN_GAME)
        return &lan_client_lobby(m->client)->seat[seat];
    return &m->seat[seat]; /* local, or the last known LAN seats */
}

int match_is_mine(const Match *m, int seat)
{
    if (m->kind == AT_CLIENT)
        return seat == m->my_seat;
    return match_seat(m, seat)->kind == SEAT_LOCAL;
}

int match_is_lan(const Match *m)  { return m->kind != AT_LOCAL; }
int match_is_host(const Match *m) { return m->kind == AT_HOST; }
MatchLink match_link(const Match *m) { return m->link; }
int match_lobby_calls(const Match *m)
{
    return m->client && m->link == LINK_ENDED &&
           lan_client_state(m->client) != LAN_IN_LOBBY;
}

const char *match_link_text(const Match *m) { return m->link_text; }

int match_actor(const Match *m)
{
    if (m->game.phase == LUDO_PH_OVER || !match_is_mine(m, m->game.turn))
        return -1;
    if (m->kind == AT_CLIENT &&
        (m->link != LINK_OK || m->awaiting_sync || m->asked_at))
        return -1;
    return m->game.turn;
}

static unsigned turn_limit(const Match *m)
{
    if (m->kind == AT_HOST)
        return lan_host_lobby(m->host)->turn_secs;
    if (m->kind == AT_CLIENT && m->client)
        return lan_client_lobby(m->client)->turn_secs;
    return 0;
}

int match_seconds_left(const Match *m, uint64_t now)
{
    unsigned limit = turn_limit(m);
    uint64_t used;
    if (!limit || m->game.phase == LUDO_PH_OVER || !m->acted_at)
        return -1;
    used = (now - m->acted_at) / 1000;
    return used >= limit ? 0 : (int)(limit - used);
}

int match_save(const Match *m, SaveGame *out)
{
    if (m->kind != AT_LOCAL || m->game.phase == LUDO_PH_OVER)
        return -1;
    memset(out, 0, sizeof *out);
    out->game = m->game;
    memcpy(out->seat, m->seat, sizeof out->seat);
    out->saved_at = (int64_t)time(NULL);
    return 0;
}

/* ---- playing (local and host) ----------------------------------------- */

static void settle(Match *m, uint64_t now)
{
    m->acted_at = now;
    m->idle_since = 0;
    memset(m->want, WANT_NOTHING, sizeof m->want);
}

static int apply_roll(Match *m, uint64_t now)
{
    LudoEvent ev;
    int seat = m->game.turn;
    int die = rng_die(&m->rng);
    if (ludo_roll(&m->game, die, &ev) != 0)
        return -1;
    if (m->host)
        lan_host_roll(m->host, seat, die, ludo_hash(&m->game));
    push_event(m, MATCH_ROLL, &ev);
    settle(m, now);
    return 0;
}

static int apply_move(Match *m, int token, uint64_t now)
{
    LudoEvent ev;
    int seat = m->game.turn;
    if (ludo_move(&m->game, token, &ev) != 0)
        return -1;
    if (m->host)
        lan_host_move(m->host, seat, token, ludo_hash(&m->game));
    push_event(m, MATCH_MOVE, &ev);
    settle(m, now);
    return 0;
}

static void play_for(Match *m, AiLevel level, uint64_t now)
{
    if (m->game.phase == LUDO_PH_ROLL)
        apply_roll(m, now);
    else if (m->game.phase == LUDO_PH_MOVE)
        apply_move(m, ai_choose(&m->game, level, &m->rng), now);
}

/* Let the seat on turn act if it is not waiting for a person. */
static void advance(Match *m, uint64_t now, int ui_idle)
{
    int s = m->game.turn;
    const Seat *seat = match_seat(m, s);
    int absent = seat->kind == SEAT_REMOTE && !seat->online;
    unsigned limit = turn_limit(m);

    if (seat->kind == SEAT_BOT || absent) {
        AiLevel level = absent ? AI_MEDIUM : (AiLevel)seat->level;
        if (!ui_idle || m->event_count)
            return;
        if (!m->idle_since)
            m->idle_since = now;
        if (now - m->idle_since >= m->pace)
            play_for(m, level, now);
        return;
    }
    if (m->want[s] != WANT_NOTHING) {
        Want want = (Want)m->want[s];
        if (m->event_count >= HOST_BACKLOG)
            return;
        m->want[s] = WANT_NOTHING;
        if (want == WANT_ROLL && m->game.phase == LUDO_PH_ROLL)
            apply_roll(m, now);
        else if (want == WANT_MOVE && m->game.phase == LUDO_PH_MOVE)
            apply_move(m, m->want_token[s], now);
        return;
    }
    if (limit && m->acted_at && now - m->acted_at > limit * 1000u + GRACE_MS) {
        info(m, s, "ran out of time");
        play_for(m, AI_MEDIUM, now);
    }
}

static void serve_clients(Match *m)
{
    LanEvent ev;
    lan_host_poll(m->host);
    while (lan_host_event(m->host, &ev)) {
        switch (ev.type) {
        case LAN_WANT_ROLL:
        case LAN_WANT_MOVE:
            if (ev.seat == m->game.turn) {
                m->want[ev.seat] = ev.type == LAN_WANT_ROLL ? WANT_ROLL
                                                            : WANT_MOVE;
                m->want_token[ev.seat] = (uint8_t)ev.token;
            }
            break;
        case LAN_WANT_SYNC:
            lan_host_sync(m->host, ev.seat, &m->game);
            break;
        case LAN_LEFT:
            m->want[ev.seat] = WANT_NOTHING;
            info(m, ev.seat, "lost the connection, a bot fills in");
            break;
        case LAN_RETURNED:
            lan_host_sync(m->host, ev.seat, &m->game);
            info(m, ev.seat, "is back");
            break;
        case LAN_CHAT:
            push_notice(m, NOTICE_CHAT, ev.seat, ev.text);
            break;
        default:
            break;
        }
    }
}

/* ---- playing (client) ------------------------------------------------- */

static void adopt_state(Match *m, const LudoGame *g, uint64_t now)
{
    m->game = *g;
    m->awaiting_sync = 0;
    m->asked_at = 0;
    m->acted_at = now;
    m->event_count = 0; /* anything still queued is history */
    push_event(m, MATCH_SYNC, NULL);
}

/* Replay the host's outcome; ask for the full state if we ever disagree. */
static void replay(Match *m, const LanEvent *ev, uint64_t now)
{
    LudoEvent out;
    int ok;
    if (m->awaiting_sync)
        return;
    if (ev->type == LAN_ROLL)
        ok = ev->seat == m->game.turn &&
             ludo_roll(&m->game, ev->die, &out) == 0;
    else
        ok = ev->seat == m->game.turn &&
             ludo_move(&m->game, ev->token, &out) == 0;
    if (!ok || ludo_hash(&m->game) != ev->hash) {
        m->awaiting_sync = 1;
        lan_client_want_sync(m->client);
        return;
    }
    m->asked_at = 0;
    m->acted_at = now;
    push_event(m, ev->type == LAN_ROLL ? MATCH_ROLL : MATCH_MOVE, &out);
}

static void lose_link(Match *m, const char *why, int final, uint64_t now)
{
    text_copy(m->link_text, sizeof m->link_text, why);
    if (m->link == LINK_OK) {
        m->link = LINK_RETRY;
        m->lost_at = now;
    }
    if (m->client)
        lan_client_close(m->client);
    m->client = NULL;
    m->asked_at = 0;
    m->retry_at = now + RETRY_GAP_MS;
    if (final || now - m->lost_at > RETRY_FOR_MS || !m->have_ticket)
        m->link = LINK_DEAD;
}

static void client_event(Match *m, const LanEvent *ev, uint64_t now)
{
    switch (ev->type) {
    case LAN_WELCOME:
        adopt_client(m, m->client);
        /* The game may have ended while we were away. */
        if (!lan_client_lobby(m->client)->playing)
            m->link = LINK_ENDED;
        break;
    case LAN_LOBBY:
        remember_seats(m);
        break;
    case LAN_START:
    case LAN_SYNC:
        m->link = LINK_OK;
        remember_seats(m);
        adopt_state(m, &ev->game, now);
        break;
    case LAN_ROLL:
    case LAN_MOVE:
        replay(m, ev, now);
        break;
    case LAN_CHAT:
        push_notice(m, NOTICE_CHAT, ev->seat, ev->text);
        break;
    case LAN_ENDED:
        m->link = LINK_ENDED;
        break;
    case LAN_CLOSED:
        lose_link(m, ev->text, ev->final, now);
        break;
    default:
        break;
    }
}

static void retry_link(Match *m, uint64_t now)
{
    char err[LAN_CHAT_CAP];
    if (now < m->retry_at)
        return;
    m->client = lan_client_open(m->address, m->name, m->my_seat, m->ticket,
                                err, sizeof err);
    if (!m->client)
        lose_link(m, err, 0, now);
}

static void follow_host(Match *m, uint64_t now)
{
    LanEvent ev;
    if (m->link == LINK_RETRY && !m->client)
        retry_link(m, now);
    if (!m->client)
        return;
    lan_client_poll(m->client);
    /* Leaving one slot free means push_event never has to skip ahead. */
    while (m->client && m->link != LINK_ENDED &&
           m->event_count < EVENT_MAX - 1 && lan_client_event(m->client, &ev))
        client_event(m, &ev, now);
    if (m->asked_at && now - m->asked_at > RESEND_MS)
        m->asked_at = 0; /* the request was dropped; let the player retry */
}

/* ---- entry points ----------------------------------------------------- */

void match_update(Match *m, uint64_t now, int ui_idle)
{
    if (!m->acted_at)
        m->acted_at = now;
    if (!ui_idle)
        m->idle_since = 0;
    if (m->kind == AT_CLIENT) {
        follow_host(m, now);
        return;
    }
    if (m->kind == AT_HOST)
        serve_clients(m);
    if (m->game.phase != LUDO_PH_OVER)
        advance(m, now, ui_idle);
}

int match_roll(Match *m, uint64_t now)
{
    if (match_actor(m) < 0 || m->game.phase != LUDO_PH_ROLL)
        return -1;
    if (m->kind == AT_CLIENT) {
        lan_client_roll(m->client);
        m->asked_at = now;
        return 0;
    }
    return apply_roll(m, now);
}

int match_move(Match *m, int token, uint64_t now)
{
    if (match_actor(m) < 0 || token < 0 || token >= LUDO_TOKENS ||
        !(ludo_legal(&m->game) >> token & 1u))
        return -1;
    if (m->kind == AT_CLIENT) {
        lan_client_move(m->client, token);
        m->asked_at = now;
        return 0;
    }
    return apply_move(m, token, now);
}

static int first_local(const Match *m)
{
    int i;
    for (i = 0; i < LUDO_SEATS; i++)
        if (match_seat(m, i)->kind == SEAT_LOCAL)
            return i;
    return -1;
}

int match_can_chat(const Match *m)
{
    return m->kind == AT_CLIENT || (m->kind == AT_HOST && first_local(m) >= 0);
}

void match_chat(Match *m, const char *text)
{
    int i;
    if (!match_can_chat(m))
        return;
    if (m->kind == AT_CLIENT) {
        if (m->client)
            lan_client_chat(m->client, text);
        return;
    }
    i = first_local(m);
    lan_host_chat(m->host, i, text);
    push_notice(m, NOTICE_CHAT, i, text);
}
