/* Matches from start to finish: local, and host plus guests over loopback. */
#include "check.h"
#include "../src/ai.h"
#include "../src/match.h"
#include "../src/net.h"
#include "../src/plat.h"
#include "../src/text.h"

static void set_seat(Seat *s, SeatKind kind, AiLevel level, const char *name)
{
    memset(s, 0, sizeof *s);
    s->kind = (uint8_t)kind;
    s->level = (uint8_t)level;
    s->online = 1;
    text_copy(s->name, sizeof s->name, name);
}

/* Drive a local match with a fake clock, so no real time passes. */
static int play_out(Match *m, uint64_t *now, int *events)
{
    MatchEvent ev;
    LudoGame last = *match_game(m);
    long steps;
    for (steps = 0; steps < 200000; steps++) {
        int actor;
        *now += 50;
        match_update(m, *now, 1);
        while (match_event(m, &ev)) {
            CHECK(ludo_valid(&ev.after));
            last = ev.after;
            (*events)++;
        }
        if (last.phase == LUDO_PH_OVER)
            return 1;
        actor = match_actor(m);
        if (actor < 0)
            continue;
        if (match_game(m)->phase == LUDO_PH_ROLL) {
            CHECK_INT(match_roll(m, *now), 0);
        } else {
            unsigned legal = ludo_legal(match_game(m));
            int token = 0;
            while (!(legal >> token & 1u))
                token++;
            CHECK_INT(match_move(m, token, *now), 0);
        }
    }
    return 0;
}

static void local_game_finishes(void)
{
    Seat seat[LUDO_SEATS];
    LudoRules rules;
    Match *m;
    uint64_t now = 1000;
    int events = 0;
    ludo_rules_classic(&rules);
    set_seat(&seat[0], SEAT_LOCAL, 0, "Ann");
    set_seat(&seat[1], SEAT_BOT, AI_EASY, "B1");
    set_seat(&seat[2], SEAT_LOCAL, 0, "Bob");
    set_seat(&seat[3], SEAT_BOT, AI_HARD, "B2");
    m = match_new_local(seat, &rules, 0, 42);
    CHECK(m != NULL);
    if (!m)
        return;
    match_set_pace(m, 100);
    CHECK_INT(match_actor(m), 0);
    CHECK_INT(match_move(m, 0, now), -1); /* must roll first */
    CHECK(play_out(m, &now, &events));
    CHECK(events > 100);
    CHECK_INT(match_actor(m), -1);
    match_free(m);
}

static void same_seed_same_game(void)
{
    Seat seat[LUDO_SEATS];
    LudoRules rules;
    uint32_t hash[2];
    int i;
    ludo_rules_quick(&rules);
    for (i = 0; i < LUDO_SEATS; i++)
        set_seat(&seat[i], SEAT_BOT, AI_MEDIUM, "Bot");
    for (i = 0; i < 2; i++) {
        uint64_t now = 1000;
        int events = 0;
        Match *m = match_new_local(seat, &rules, -1, 7);
        CHECK(play_out(m, &now, &events));
        hash[i] = ludo_hash(match_game(m));
        match_free(m);
    }
    CHECK_INT(hash[0], hash[1]);
}

static void saved_game_resumes(void)
{
    Seat seat[LUDO_SEATS];
    LudoRules rules;
    SaveGame save;
    Match *m, *again;
    uint64_t now = 1000;
    int events = 0, i;
    ludo_rules_classic(&rules);
    for (i = 0; i < LUDO_SEATS; i++)
        set_seat(&seat[i], i % 2 ? SEAT_CLOSED : SEAT_BOT, AI_MEDIUM, "Bot");
    m = match_new_local(seat, &rules, 0, 3);
    for (i = 0; i < 400; i++) {
        MatchEvent ev;
        match_update(m, now += 200, 1);
        while (match_event(m, &ev)) {
        }
    }
    CHECK_INT(match_save(m, &save), 0);
    again = match_new_resume(&save, 4);
    CHECK_INT(ludo_hash(match_game(again)), ludo_hash(match_game(m)));
    CHECK(play_out(again, &now, &events));
    match_free(m);
    match_free(again);
}

/* ---- network ----------------------------------------------------------- */

typedef struct {
    LanClient *lan;
    Match *m;
    LudoGame shown;
    int ready, chats, infos;
    char address[32];
} Guest;

static void guest_lobby(Guest *g)
{
    LanEvent ev;
    lan_client_poll(g->lan);
    while (!g->m && lan_client_event(g->lan, &ev)) {
        if (ev.type == LAN_WELCOME)
            lan_client_ready(g->lan, 1);
        if (ev.type == LAN_START) {
            g->shown = ev.game;
            g->m = match_new_client(g->lan, &ev.game, "Guest");
        }
    }
}

static void drain(Match *m, LudoGame *shown, int *chats, int *infos)
{
    MatchEvent ev;
    Notice n;
    while (match_event(m, &ev))
        *shown = ev.after;
    while (match_notice(m, &n)) {
        if (n.type == NOTICE_CHAT)
            (*chats)++;
        else
            (*infos)++;
    }
}

static void act(Match *m, uint64_t now)
{
    unsigned legal;
    int token = 0;
    if (match_actor(m) < 0)
        return;
    if (match_game(m)->phase == LUDO_PH_ROLL) {
        match_roll(m, now);
        return;
    }
    legal = ludo_legal(match_game(m));
    while (legal && !(legal >> token & 1u))
        token++;
    if (legal)
        match_move(m, token, now);
}

static int all_ready(const LanHost *h)
{
    const Lobby *l = lan_host_lobby((LanHost *)h);
    int i, n = 0;
    for (i = 0; i < LUDO_SEATS; i++)
        n += l->seat[i].kind == SEAT_REMOTE && l->seat[i].ready;
    return n == 2;
}

/* Stands between a guest and the host so that a test can cut the cable. */
typedef struct {
    NetSock listener, side[2];
    NetAddr host;
} Relay;

#define RELAY_PORT 48700

static void relay_cut(Relay *r)
{
    net_close(&r->side[0]);
    net_close(&r->side[1]);
}

static void relay_open(Relay *r, uint16_t host_port)
{
    r->listener = net_tcp_listen(RELAY_PORT);
    r->side[0] = r->side[1] = NET_NONE;
    r->host.ip = NET_LOOPBACK;
    r->host.port = host_port;
    CHECK(r->listener != NET_NONE);
}

static void relay_run(Relay *r)
{
    char buf[2048];
    NetAddr from;
    NetStatus status;
    int i, n = 0;
    if (r->side[0] == NET_NONE) {
        r->side[0] = net_tcp_accept(r->listener, &from);
        if (r->side[0] == NET_NONE)
            return;
        r->side[1] = net_tcp_connect(r->host, &status);
    }
    if (net_tcp_status(r->side[1]) != NET_OK)
        return;
    for (i = 0; i < 2 && n >= 0; i++) {
        while ((n = net_recv(r->side[i], buf, sizeof buf)) > 0) {
            int at = 0, sent = 0;
            for (; at < n && sent >= 0; at += sent)
                sent = net_send(r->side[!i], buf + at, n - at);
        }
    }
    if (n < 0)
        relay_cut(r);
}

static LanHost *open_room(Guest guest[2], Relay *relay)
{
    Lobby lobby;
    LanHost *h;
    char err[LAN_CHAT_CAP];
    int i;
    memset(&lobby, 0, sizeof lobby);
    text_copy(lobby.room, sizeof lobby.room, "Test room");
    ludo_rules_quick(&lobby.rules);
    set_seat(&lobby.seat[0], SEAT_LOCAL, 0, "Host");
    set_seat(&lobby.seat[1], SEAT_OPEN, 0, "");
    set_seat(&lobby.seat[2], SEAT_BOT, AI_MEDIUM, "Bot");
    set_seat(&lobby.seat[3], SEAT_OPEN, 0, "");
    h = lan_host_open(&lobby, 48650, 0, err, sizeof err);
    if (!h)
        return NULL;
    memset(guest, 0, 2 * sizeof *guest);
    relay_open(relay, lan_host_port(h));
    for (i = 0; i < 2; i++) {
        snprintf(guest[i].address, sizeof guest[i].address, "127.0.0.1:%u",
                 i ? RELAY_PORT : (unsigned)lan_host_port(h));
        guest[i].lan = lan_client_open(guest[i].address, "Guest", -1, NULL,
                                       err, sizeof err);
        CHECK(guest[i].lan != NULL);
    }
    return h;
}

/* When the host means to leave, guests learn so at once and do not retry. */
static void host_leaves(LanHost *h, Match *hm, Match *guest)
{
    uint64_t end = plat_now_ms() + 3000;
    match_free(hm);
    lan_host_close(h);
    while (guest && match_link(guest) != LINK_DEAD && plat_now_ms() < end) {
        match_update(guest, plat_now_ms(), 1);
        plat_sleep_ms(1);
    }
    CHECK(guest && match_link(guest) == LINK_DEAD);
    CHECK_STR(guest ? match_link_text(guest) : "", "The host closed the game");
}

/* Host, bot and two guests; one guest is cut off mid-game and returns. */
static void network_game_stays_in_step(void)
{
    Guest guest[2];
    Relay relay;
    LanHost *h = open_room(guest, &relay);
    Match *hm = NULL;
    LudoGame shown;
    LanEvent ev;
    uint64_t end = plat_now_ms() + 25000, now;
    int cut = 0, chats = 0, infos = 0, i, lost = 0, rejoined = 0, finished = 0;

    CHECK(h != NULL);
    if (!h)
        return;
    while (!finished && (now = plat_now_ms()) < end) {
        if (!hm) {
            lan_host_poll(h);
            while (lan_host_event(h, &ev)) {
            }
            if (all_ready(h)) {
                hm = match_new_host(h);
                CHECK(hm != NULL);
                match_set_pace(hm, 0);
                shown = *match_game(hm);
                match_chat(hm, "hello");
            }
        } else {
            match_update(hm, now, 1);
            drain(hm, &shown, &chats, &infos);
            act(hm, now);
        }
        for (i = 0; i < 2; i++) {
            if (!guest[i].m) {
                guest_lobby(&guest[i]);
                continue;
            }
            match_update(guest[i].m, now, 1);
            drain(guest[i].m, &guest[i].shown, &guest[i].chats,
                  &guest[i].infos);
            act(guest[i].m, now);
        }
        relay_run(&relay);
        if (hm && !lost && guest[1].m && match_game(hm)->turn_no >= 6) {
            if (!cut)
                relay_cut(&relay);
            cut = 1;
            lost = match_link(guest[1].m) == LINK_RETRY;
        }
        rejoined = lost && match_link(guest[1].m) == LINK_OK;
        finished = hm && match_game(hm)->phase == LUDO_PH_OVER &&
                   guest[0].m && rejoined &&
                   ludo_hash(&guest[0].shown) == ludo_hash(match_game(hm)) &&
                   ludo_hash(&guest[1].shown) == ludo_hash(match_game(hm));
        plat_sleep_ms(1);
    }
    CHECK(finished);
    CHECK(lost);
    CHECK(rejoined);
    host_leaves(h, hm, guest[0].m);
    CHECK(infos > 0);
    CHECK(guest[0].chats > 0);
    for (i = 0; i < 2; i++) {
        if (guest[i].m)
            match_free(guest[i].m);
        else if (guest[i].lan)
            lan_client_close(guest[i].lan);
    }
    relay_cut(&relay);
    net_close(&relay.listener);
}

int main(void)
{
    CHECK_INT(lan_init(), 0);
    RUN(local_game_finishes);
    RUN(same_seed_same_game);
    RUN(saved_game_resumes);
    RUN(network_game_stays_in_step);
    lan_shutdown();
    return CHECK_REPORT("match");
}
