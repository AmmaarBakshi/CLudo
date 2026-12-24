/* test_lan.c - hosting, joining, playing and finding games over loopback.
 *
 * Both sides live in this one process and are polled in turn. Timeouts are
 * tested by moving the network clock ahead instead of waiting.
 */
#include <stdint.h>
#include <stdlib.h>

#include "check.h"
#include "../src/lan.h"
#include "../src/net.h"
#include "../src/plat.h"
#include "../src/proto.h"
#include "../src/text.h"

#define CLIENTS     5
#define PATIENCE_MS 4000 /* real time; only ever used up by a failure */

static LanHost *host;
static LanClient *client[CLIENTS];
static char where[64]; /* the host's address */
static LanEvent ev;

/* ---- driving both sides ------------------------------------------------ */

static uint16_t test_port(void)
{
    /* Below the ranges systems use for outgoing connections, and different on
     * every run, so that parallel test programs stay out of each other's way. */
    uint16_t r;
    plat_entropy(&r, sizeof r);
    return (uint16_t)(20000 + r % 12000);
}

static Lobby test_lobby(void)
{
    Lobby l;
    int i;
    memset(&l, 0, sizeof l);
    strcpy(l.room, "Test room");
    ludo_rules_quick(&l.rules);
    l.turn_secs = 20;
    l.seat[0].kind = SEAT_LOCAL;
    strcpy(l.seat[0].name, "Hanna");
    for (i = 1; i < LUDO_SEATS; i++)
        l.seat[i].kind = SEAT_OPEN;
    return l;
}

static LanHost *open_host(const Lobby *l, int discoverable)
{
    char err[128];
    LanHost *h = NULL;
    int tries;
    for (tries = 0; tries < 5 && !h; tries++)
        h = lan_host_open(l, test_port(), discoverable, err, sizeof err);
    if (!h) {
        printf("cannot host: %s\n", err);
        exit(1);
    }
    snprintf(where, sizeof where, "127.0.0.1:%u",
             (unsigned)lan_host_port(h));
    return h;
}

static void set_up(void)
{
    Lobby l = test_lobby();
    host = open_host(&l, 0);
}

static void tear_down(void)
{
    int i;
    for (i = 0; i < CLIENTS; i++) {
        lan_client_close(client[i]);
        client[i] = NULL;
    }
    lan_host_close(host);
    host = NULL;
}

static void pump_once(void)
{
    int i;
    if (host)
        lan_host_poll(host);
    for (i = 0; i < CLIENTS; i++)
        if (client[i])
            lan_client_poll(client[i]);
}

static void pump(int times)
{
    while (times-- > 0) {
        pump_once();
        plat_sleep_ms(1);
    }
}

/* Let network time pass while everybody keeps polling. */
static void pass_time(unsigned ms)
{
    for (; ms >= 500; ms -= 500) {
        net_skip_ms(500);
        pump_once();
        pump_once();
        pump(3); /* what was just sent needs a little real time to arrive */
    }
}

/* Wait for the next event of a type in `ev`, skipping others. */
static int host_sees(LanEventType type)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    unsigned spins = 0;
    while (plat_now_ms() < until) {
        while (lan_host_event(host, &ev))
            if (ev.type == type)
                return 1;
        pump_once();
        if (++spins > 50)
            plat_sleep_ms(1);
    }
    return 0;
}

static int client_sees(int c, LanEventType type)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    unsigned spins = 0;
    while (plat_now_ms() < until) {
        while (lan_client_event(client[c], &ev))
            if (ev.type == type)
                return 1;
        pump_once();
        if (++spins > 50)
            plat_sleep_ms(1);
    }
    return 0;
}

static LanClient *dial(const char *name, int want, const uint8_t *ticket)
{
    char err[128] = "";
    LanClient *c = lan_client_open(where, name, want, ticket, err,
                                   sizeof err);
    CHECK_STR(err, "");
    return c;
}

/* Join and wait until both sides know. */
static int join(int c, const char *name, int want)
{
    client[c] = dial(name, want, NULL);
    if (!client_sees(c, LAN_WELCOME))
        return -1;
    return host_sees(LAN_JOINED) ? ev.seat : -1;
}

static void drain(void)
{
    int i;
    pump(2);
    while (lan_host_event(host, &ev)) {
    }
    for (i = 0; i < CLIENTS; i++)
        while (client[i] && lan_client_event(client[i], &ev)) {
        }
}

static void start_game(LudoGame *g)
{
    const Lobby *l = lan_host_lobby(host);
    unsigned mask = 0;
    int i;
    for (i = 0; i < LUDO_SEATS; i++)
        if (l->seat[i].kind != SEAT_OPEN && l->seat[i].kind != SEAT_CLOSED)
            mask |= 1u << i;
    CHECK_INT(ludo_init(g, &l->rules, mask, 0), 0);
    lan_host_start(host, g);
}

/* ---- the lobby --------------------------------------------------------- */

static void joining_and_choosing_seats(void)
{
    const Lobby *l;
    set_up();
    l = lan_host_lobby(host);

    client[0] = dial("Ada", 2, NULL);
    CHECK_INT(lan_client_state(client[0]), LAN_CONNECTING);
    CHECK_INT(lan_client_seat(client[0]), -1);
    CHECK(client_sees(0, LAN_WELCOME));
    CHECK_INT(ev.seat, 2);
    CHECK_INT(lan_client_seat(client[0]), 2);
    CHECK_INT(lan_client_state(client[0]), LAN_IN_LOBBY);
    CHECK_STR(lan_client_lobby(client[0])->room, "Test room");
    CHECK_STR(lan_client_lobby(client[0])->seat[0].name, "Hanna");
    CHECK_STR(lan_client_lobby(client[0])->seat[2].name, "Ada");
    CHECK_INT(lan_client_lobby(client[0])->turn_secs, 20);
    CHECK(host_sees(LAN_JOINED));
    CHECK_INT(ev.seat, 2);
    CHECK_STR(ev.text, "Ada");
    CHECK_INT(l->seat[2].kind, SEAT_REMOTE);
    CHECK_INT(l->seat[2].online, 1);

    CHECK_INT(join(1, "Bob", 2), 1); /* taken: first open one instead */
    CHECK(client_sees(0, LAN_LOBBY));
    CHECK_INT(join(2, "Cy", -1), 3);

    client[3] = dial("Dee", 1, NULL);
    CHECK(client_sees(3, LAN_CLOSED));
    CHECK_STR(ev.text, "The room is full");
    CHECK_INT(lan_client_state(client[3]), LAN_OFFLINE);
    tear_down();
}

static void equal_names_are_told_apart(void)
{
    const Lobby *l;
    set_up();
    l = lan_host_lobby(host);
    CHECK_INT(join(0, "Hanna", 1), 1);
    CHECK_STR(l->seat[1].name, "Hanna 2");
    CHECK_INT(join(1, "Hanna", 2), 2);
    CHECK_STR(l->seat[2].name, "Hanna 3");
    tear_down();

    set_up();
    l = lan_host_lobby(host);
    CHECK_INT(join(0, "sixteen bytes ok", 1), 1);
    CHECK_INT(join(1, "sixteen bytes ok", 2), 2);
    CHECK_STR(l->seat[2].name, "sixteen bytes 2");
    CHECK_INT(join(2, "\x1b\x07", 3), 3);
    CHECK_STR(l->seat[3].name, "Player");
    tear_down();
}

static void ready_and_chat(void)
{
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    drain();

    lan_client_ready(client[0], 1);
    CHECK(host_sees(LAN_READY));
    CHECK_INT(ev.seat, 1);
    CHECK_INT(lan_host_lobby(host)->seat[1].ready, 1);
    CHECK(client_sees(1, LAN_LOBBY));
    CHECK_INT(lan_client_lobby(client[1])->seat[1].ready, 1);
    lan_client_ready(client[0], 0);
    CHECK(host_sees(LAN_READY));
    CHECK_INT(lan_host_lobby(host)->seat[1].ready, 0);

    /* Everybody hears it, the speaker included. */
    lan_client_chat(client[0], "hi \x1b[31mthere\n");
    CHECK(host_sees(LAN_CHAT));
    CHECK_INT(ev.seat, 1);
    CHECK_STR(ev.text, "hi [31mthere");
    CHECK(client_sees(0, LAN_CHAT));
    CHECK_INT(ev.seat, 1);
    CHECK(client_sees(1, LAN_CHAT));
    CHECK_INT(ev.seat, 1);
    CHECK_STR(ev.text, "hi [31mthere");

    lan_host_chat(host, 0, "welcome");
    CHECK(client_sees(1, LAN_CHAT));
    CHECK_INT(ev.seat, 0);
    CHECK_STR(ev.text, "welcome");
    tear_down();
}

static void the_host_changes_the_lobby(void)
{
    Lobby *l;
    set_up();
    l = lan_host_lobby(host);
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    drain();

    l->turn_secs = 45;
    l->seat[3].kind = SEAT_BOT;
    l->seat[3].level = 1;
    strcpy(l->seat[3].name, "Robo");
    lan_host_publish(host);
    CHECK(client_sees(0, LAN_LOBBY));
    CHECK_INT(lan_client_lobby(client[0])->turn_secs, 45);
    CHECK_STR(lan_client_lobby(client[0])->seat[3].name, "Robo");

    /* Giving a seat away disconnects whoever sat there. */
    l->seat[1].kind = SEAT_CLOSED;
    lan_host_publish(host);
    CHECK(client_sees(0, LAN_CLOSED));
    CHECK_STR(ev.text, "The host gave your seat away");

    lan_host_kick(host, 2, "Too slow, sorry");
    CHECK_INT(l->seat[2].kind, SEAT_OPEN);
    CHECK(client_sees(1, LAN_CLOSED));
    CHECK_STR(ev.text, "Too slow, sorry");
    CHECK(host_sees(LAN_LEFT));
    CHECK_INT(ev.seat, 2);
    CHECK_STR(ev.text, "Bob");
    tear_down();
}

static void leaving_the_lobby_frees_the_seat(void)
{
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    drain();
    lan_client_close(client[0]);
    client[0] = NULL;
    CHECK(host_sees(LAN_LEFT));
    CHECK_INT(ev.seat, 1);
    CHECK_STR(ev.text, "Ada");
    CHECK_INT(lan_host_lobby(host)->seat[1].kind, SEAT_OPEN);
    CHECK(client_sees(1, LAN_LOBBY));
    CHECK_INT(lan_client_lobby(client[1])->seat[1].kind, SEAT_OPEN);
    CHECK_INT(join(0, "Eve", 1), 1);
    tear_down();
}

static void closing_the_host_says_why(void)
{
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    lan_host_close(host);
    host = NULL;
    CHECK(client_sees(0, LAN_CLOSED));
    CHECK_STR(ev.text, "The host closed the game");
    CHECK(client_sees(1, LAN_CLOSED));
    CHECK_STR(ev.text, "The host closed the game");
    CHECK_INT(lan_client_state(client[1]), LAN_OFFLINE);
    tear_down();
}

/* ---- playing ----------------------------------------------------------- */

static uint32_t dice_state = 2463534242u;

static int next_die(void)
{
    dice_state ^= dice_state << 13;
    dice_state ^= dice_state >> 17;
    dice_state ^= dice_state << 5;
    return 1 + (int)(dice_state % 6);
}

static int first_legal(const LudoGame *g)
{
    int t = 0;
    while (t < LUDO_TOKENS && !(ludo_legal(g) >> t & 1u))
        t++;
    return t;
}

static void host_roll(LudoGame *g)
{
    LudoEvent out;
    int seat = g->turn, die = next_die();
    CHECK_INT(ludo_roll(g, die, &out), 0);
    lan_host_roll(host, seat, die, ludo_hash(g));
}

static void host_move(LudoGame *g, int token)
{
    LudoEvent out;
    int seat = g->turn;
    CHECK_INT(ludo_move(g, token, &out), 0);
    lan_host_move(host, seat, token, ludo_hash(g));
}

/* Replay one event on a client's own copy, as the real game does. */
static int replay(LudoGame *g)
{
    LudoEvent out;
    int ok;
    if (ev.type != LAN_ROLL && ev.type != LAN_MOVE)
        return 0;
    ok = ev.seat == g->turn &&
         (ev.type == LAN_ROLL ? ludo_roll(g, ev.die, &out)
                              : ludo_move(g, ev.token, &out)) == 0;
    CHECK(ok && ludo_hash(g) == ev.hash);
    return 1;
}

/* Three devices and a bot play until the ranking is known. Clients only act
 * through requests and only learn outcomes from the host. */
static void a_whole_game(void)
{
    const uint64_t until = plat_now_ms() + 2 * PATIENCE_MS;
    LudoGame truth, copy[3];
    int asked[3] = {0, 0, 0}, over = 0, c, actions = 0;

    set_up();
    lan_host_lobby(host)->seat[0].kind = SEAT_BOT;
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    CHECK_INT(join(2, "Cy", 3), 3);
    drain();
    start_game(&truth);
    for (c = 0; c < 3; c++) {
        CHECK(client_sees(c, LAN_LOBBY));
        CHECK_INT(lan_client_lobby(client[c])->playing, 1);
        CHECK(client_sees(c, LAN_START));
        CHECK_INT(ev.seat, c + 1);
        CHECK_INT(lan_client_state(client[c]), LAN_IN_GAME);
        copy[c] = ev.game;
        CHECK_INT(ludo_hash(&copy[c]), ludo_hash(&truth));
    }
    while (over < 3 && plat_now_ms() < until) {
        pump_once();
        while (lan_host_event(host, &ev)) {
            if (ev.type == LAN_WANT_ROLL) {
                CHECK_INT(ev.seat, truth.turn);
                host_roll(&truth);
            } else if (ev.type == LAN_WANT_MOVE) {
                CHECK_INT(ev.seat, truth.turn);
                host_move(&truth, ev.token);
            }
            actions++;
        }
        if (truth.turn == 0 && truth.phase == LUDO_PH_ROLL)
            host_roll(&truth);
        else if (truth.turn == 0 && truth.phase == LUDO_PH_MOVE)
            host_move(&truth, first_legal(&truth));
        for (over = c = 0; c < 3; c++) {
            LudoGame *g = &copy[c];
            while (lan_client_event(client[c], &ev))
                if (replay(g))
                    asked[c] = 0;
            if (g->phase == LUDO_PH_OVER) {
                over++;
            } else if (g->turn == c + 1 && !asked[c]) {
                if (g->phase == LUDO_PH_ROLL)
                    lan_client_roll(client[c]);
                else
                    lan_client_move(client[c], first_legal(g));
                asked[c] = 1;
            }
        }
    }
    CHECK_INT(over, 3);
    CHECK(actions > 50);
    CHECK_INT(truth.phase, LUDO_PH_OVER);
    for (c = 0; c < 3; c++)
        CHECK(memcmp(copy[c].rank, truth.rank, sizeof truth.rank) == 0);

    lan_client_ready(client[0], 1); /* too early: ignored during a game */
    pump(5);
    lan_host_end(host);
    CHECK(client_sees(0, LAN_LOBBY));
    CHECK(client_sees(0, LAN_ENDED));
    CHECK_INT(lan_client_state(client[0]), LAN_IN_LOBBY);
    CHECK_INT(lan_client_lobby(client[0])->playing, 0);
    CHECK_INT(lan_client_lobby(client[0])->seat[1].ready, 0);
    tear_down();
}

static void a_running_game_admits_nobody_new(void)
{
    LudoGame g;
    uint8_t wrong[LAN_TICKET];
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    start_game(&g);
    client[1] = dial("Eve", 2, NULL);
    CHECK(client_sees(1, LAN_CLOSED));
    CHECK_STR(ev.text, "A game is already running in this room");
    memset(wrong, 7, sizeof wrong);
    client[2] = dial("Mal", 1, wrong);
    CHECK(client_sees(2, LAN_CLOSED));
    CHECK_STR(ev.text, "A game is already running in this room");
    CHECK_INT(lan_client_state(client[0]), LAN_IN_GAME);
    tear_down();
}

static void a_dropped_player_comes_back(void)
{
    uint8_t ticket[LAN_TICKET];
    LudoGame g;
    int i;
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    memcpy(ticket, lan_client_ticket(client[0]), LAN_TICKET);
    CHECK(memcmp(ticket, lan_client_ticket(client[1]), LAN_TICKET) != 0);
    start_game(&g);
    CHECK(client_sees(0, LAN_START));

    lan_client_close(client[0]);
    client[0] = NULL;
    CHECK(host_sees(LAN_LEFT));
    CHECK_INT(ev.seat, 1);
    CHECK_INT(lan_host_lobby(host)->seat[1].kind, SEAT_REMOTE);
    CHECK_INT(lan_host_lobby(host)->seat[1].online, 0);
    CHECK_STR(lan_host_lobby(host)->seat[1].name, "Ada");
    /* Lobbies from before the drop may still be on their way. */
    for (i = 0; i < 5 && lan_client_lobby(client[1])->seat[1].online; i++)
        CHECK(client_sees(1, LAN_LOBBY));
    CHECK_INT(lan_client_lobby(client[1])->seat[1].online, 0);

    client[0] = dial("Somebody", 3, ticket);
    CHECK(host_sees(LAN_RETURNED));
    CHECK_INT(ev.seat, 1);
    CHECK_STR(lan_host_lobby(host)->seat[1].name, "Ada");
    CHECK_INT(lan_host_lobby(host)->seat[1].online, 1);
    host_roll(&g); /* before the full state: must not confuse the client */
    lan_host_sync(host, 1, &g);
    CHECK(client_sees(0, LAN_WELCOME));
    CHECK_INT(ev.seat, 1);
    pump(5);
    while (lan_client_event(client[0], &ev) && ev.type != LAN_START)
        CHECK_INT(ev.type, LAN_LOBBY);
    CHECK_INT(ev.type, LAN_START);
    CHECK_INT(ludo_hash(&ev.game), ludo_hash(&g));
    CHECK_INT(lan_client_state(client[0]), LAN_IN_GAME);

    /* From now on a full state is only a correction. */
    lan_client_want_sync(client[0]);
    CHECK(host_sees(LAN_WANT_SYNC));
    CHECK_INT(ev.seat, 1);
    lan_host_sync(host, ev.seat, &g);
    CHECK(client_sees(0, LAN_SYNC));
    CHECK_INT(ludo_hash(&ev.game), ludo_hash(&g));
    tear_down();
}

static void a_ticket_beats_a_stale_connection(void)
{
    LudoGame g;
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    start_game(&g);
    drain();
    client[1] = dial("Ada", -1, lan_client_ticket(client[0]));
    CHECK(host_sees(LAN_RETURNED));
    CHECK_INT(ev.seat, 1);
    CHECK(client_sees(1, LAN_WELCOME));
    CHECK_INT(ev.seat, 1);
    CHECK(client_sees(0, LAN_CLOSED));
    CHECK_STR(ev.text, "You joined again from elsewhere");
    drain();
    CHECK_INT(lan_host_lobby(host)->seat[1].online, 1);
    CHECK_INT(lan_client_state(client[1]), LAN_IN_LOBBY); /* no sync yet */

    /* The same in the lobby: the seat is taken over, not a second one. */
    lan_host_end(host);
    client[2] = dial("Ada", -1, lan_client_ticket(client[1]));
    CHECK(client_sees(2, LAN_WELCOME));
    CHECK_INT(ev.seat, 1);
    CHECK_STR(lan_host_lobby(host)->seat[1].name, "Ada");
    CHECK_INT(lan_host_lobby(host)->seat[2].kind, SEAT_OPEN);
    tear_down();
}

static void ending_a_game_releases_absent_players(void)
{
    uint8_t ticket[LAN_TICKET];
    LudoGame g;
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    memcpy(ticket, lan_client_ticket(client[0]), LAN_TICKET);
    start_game(&g);
    lan_client_close(client[0]);
    client[0] = NULL;
    CHECK(host_sees(LAN_LEFT));
    lan_host_kick(host, 2, "");
    CHECK(client_sees(1, LAN_CLOSED));
    CHECK_STR(ev.text, "The host removed you");
    CHECK(host_sees(LAN_LEFT));
    CHECK_INT(lan_host_lobby(host)->seat[2].kind, SEAT_REMOTE);
    /* A kicked player's ticket is void, unlike that of a dropped one. */
    client[2] = dial("Bob", 2, lan_client_ticket(client[1]));
    CHECK(client_sees(2, LAN_CLOSED));
    lan_host_end(host);
    CHECK_INT(lan_host_lobby(host)->seat[1].kind, SEAT_OPEN);
    CHECK_INT(lan_host_lobby(host)->seat[2].kind, SEAT_OPEN);
    /* An old ticket is no obstacle to joining as anybody else would. */
    client[3] = dial("Ada", 1, ticket);
    CHECK(client_sees(3, LAN_WELCOME));
    CHECK_INT(ev.seat, 1);
    CHECK_INT(lan_client_lobby(client[3])->playing, 0);
    tear_down();
}

/* ---- queues ------------------------------------------------------------ */

static void slow_applications_lose_nothing(void)
{
    const int total = 1500;
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    LudoGame g;
    int sent = 0, got = 0;

    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    start_game(&g);
    CHECK(client_sees(0, LAN_START));

    /* The client application looks at one event per frame only. */
    while (got < total && plat_now_ms() < until) {
        int burst;
        for (burst = 0; burst < 3 && sent < total; burst++, sent++)
            lan_host_roll(host, sent % 4, 1 + sent % 6, (uint32_t)sent);
        pump_once();
        if (lan_client_event(client[0], &ev) && ev.type == LAN_ROLL)
            CHECK_INT(ev.hash, got++);
    }
    CHECK_INT(got, total);

    /* The host application is away while requests pile up. */
    for (sent = 0; sent < 600; sent++) {
        lan_client_move(client[0], sent * 7 % 4);
        pump_once();
    }
    pass_time(12000);
    for (got = 0; got < 600 && host_sees(LAN_WANT_MOVE); got++)
        CHECK_INT(ev.token, got * 7 % 4);
    CHECK_INT(got, 600);
    CHECK_INT(lan_client_state(client[0]), LAN_IN_GAME);
    tear_down();
}

/* ---- time -------------------------------------------------------------- */

static void silence_ends_a_connection(void)
{
    LanClient *frozen;
    int i;
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    CHECK_INT(join(1, "Bob", 2), 2);
    drain();
    frozen = client[0];
    client[0] = NULL; /* no longer polled */
    pass_time(6000);
    CHECK_INT(lan_host_lobby(host)->seat[1].kind, SEAT_REMOTE);
    pass_time(4000);
    CHECK(host_sees(LAN_LEFT));
    CHECK_INT(ev.seat, 1);
    CHECK_INT(lan_client_state(client[1]), LAN_IN_LOBBY);
    /* A jump of our clock between ping and pong spoils the measurement. */
    for (i = 0; i < 10 && lan_client_ping_ms(client[1]) >= 500; i++) {
        pass_time(2000);
        pump(20);
    }
    CHECK(lan_client_ping_ms(client[1]) >= 0);
    CHECK(lan_client_ping_ms(client[1]) < 500);
    lan_client_close(frozen);

    /* Now the host freezes. */
    {
        LanHost *stuck = host;
        host = NULL;
        pass_time(10000);
        CHECK(client_sees(1, LAN_CLOSED));
        CHECK_STR(ev.text, "The host stopped answering");
        host = stuck;
    }
    tear_down();
}

static void our_own_absence_is_forgiven(void)
{
    set_up();
    CHECK_INT(join(0, "Ada", 1), 1);
    drain();
    net_skip_ms(60000); /* the laptop was closed for a minute */
    pump(8);
    CHECK_INT(lan_client_state(client[0]), LAN_IN_LOBBY);
    CHECK_INT(lan_host_lobby(host)->seat[1].kind, SEAT_REMOTE);
    tear_down();
}

/* ---- addresses and failures -------------------------------------------- */

static void check_bad_address(const char *address)
{
    char err[128] = "";
    LanClient *c = lan_client_open(address, "Ada", -1, NULL, err, sizeof err);
    CHECK(c == NULL);
    CHECK(strstr(err, "not an address") != NULL);
    lan_client_close(c);
}

static void bad_addresses_are_explained(void)
{
    check_bad_address("");
    check_bad_address("   ");
    check_bad_address(":47650");
    check_bad_address("192.168.1");
    check_bad_address("192.168.1.256");
    check_bad_address("1.2.3.4.5");
    check_bad_address("192.168.1.5:");
    check_bad_address("192.168.1.5:0");
    check_bad_address("192.168.1.5:65536");
    check_bad_address("192.168.1.5:123456789012");
    check_bad_address("192.168.1.5:47x");
    check_bad_address("fe80::1");
}

static void a_failed_connection_is_explained(void)
{
    char want[96];
    NetSock mute;
    unsigned port = 0;
    int tries;

    /* Nobody listens where a host has just closed. */
    set_up();
    lan_host_close(host);
    host = NULL;
    client[0] = dial("Ada", -1, NULL);
    snprintf(want, sizeof want, "No game is running at %s", where);
    CHECK(client_sees(0, LAN_CLOSED)); /* Windows takes 2 s for this */
    CHECK_STR(ev.text, want);

    /* Somebody listens but never says a word. */
    mute = NET_NONE;
    for (tries = 0; tries < 20 && mute == NET_NONE; tries++)
        mute = net_tcp_listen((uint16_t)(port = test_port()));
    CHECK(mute != NET_NONE);
    snprintf(where, sizeof where, " 127.0.0.1:%u ", port);
    client[1] = dial("Bob", -1, NULL);
    pump(5);
    CHECK_INT(lan_client_state(client[1]), LAN_CONNECTING);
    pass_time(7000);
    CHECK(client_sees(1, LAN_CLOSED));
    snprintf(want, sizeof want, "127.0.0.1:%u does not answer", port);
    CHECK(strncmp(ev.text, want, strlen(want)) == 0);
    net_close(&mute);
    tear_down();
}

static void host_names_work_too(void)
{
    char named[64];
    set_up();
    snprintf(named, sizeof named, "localhost:%u",
             (unsigned)lan_host_port(host));
    strcpy(where, named);
    CHECK_INT(join(0, "Ada", 1), 1);
    tear_down();
}

static void a_taken_port_is_skipped(void)
{
    char err[128] = "";
    Lobby l = test_lobby();
    LanHost *second, *usual;

    set_up();
    second = lan_host_open(&l, lan_host_port(host), 0, err, sizeof err);
    CHECK(second != NULL);
    if (second) {
        CHECK(lan_host_port(second) > lan_host_port(host));
        CHECK(lan_host_port(second) < lan_host_port(host) + LAN_PORT_TRIES);
    }
    lan_host_close(second);

    usual = lan_host_open(&l, 0, 0, err, sizeof err);
    if (usual) {
        CHECK(lan_host_port(usual) >= LAN_PORT);
        CHECK(lan_host_port(usual) < LAN_PORT + LAN_PORT_TRIES);
    } else {
        CHECK(strstr(err, "in use") != NULL); /* somebody is playing */
    }
    lan_host_close(usual);
    tear_down();
}

/* ---- finding games ----------------------------------------------------- */

static int scan_until(LanScan *s, LanRoom *room, int max, int want)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    int n = 0;
    while (plat_now_ms() < until) {
        pump_once();
        lan_scan_poll(s);
        n = lan_scan_list(s, room, max);
        if (n == want)
            break;
        plat_sleep_ms(1);
    }
    return n;
}

static void scanning_finds_the_host(void)
{
    LanRoom room[4];
    Lobby l = test_lobby();
    char tail[16];
    LudoGame g;
    LanScan *s;
    LanHost *hidden;
    int i;

    host = open_host(&l, 1);
    CHECK_INT(join(0, "Ada", 1), 1);
    s = lan_scan_open_at(lan_host_port(host));
    CHECK(s != NULL);
    if (!s) {
        tear_down();
        return;
    }
    CHECK_INT(scan_until(s, room, 4, 1), 1);
    CHECK_STR(room[0].room, "Test room");
    CHECK_STR(room[0].host, "Hanna");
    CHECK_INT(room[0].players, 2);
    CHECK_INT(room[0].seats, 4);
    CHECK_INT(room[0].playing, 0);
    CHECK_INT(room[0].compatible, 1);
    snprintf(tail, sizeof tail, ":%u", (unsigned)lan_host_port(host));
    CHECK(strstr(room[0].address, tail) != NULL);

    /* Heard through every interface, listed once, and the address works. */
    for (i = 0; i < 6; i++) {
        net_skip_ms(500);
        pump(2);
        lan_scan_poll(s);
        pump(2);
    }
    CHECK_INT(lan_scan_list(s, room, 4), 1);
    text_copy(where, sizeof where, room[0].address);
    CHECK_INT(join(1, "Bob", 2), 2);
    start_game(&g);
    net_skip_ms(1000);
    for (i = 0; i < 200 && !room[0].playing; i++) {
        lan_scan_poll(s);
        pump(1);
        lan_scan_list(s, room, 4);
    }
    CHECK_INT(room[0].playing, 1);
    CHECK_INT(room[0].players, 3);

    /* A host that does not want to be found stays quiet. */
    hidden = lan_host_open(&l, lan_host_port(host), 0, tail, sizeof tail);
    for (i = 0; i < 4; i++) {
        net_skip_ms(500);
        pump(2);
        if (hidden)
            lan_host_poll(hidden);
        lan_scan_poll(s);
    }
    CHECK_INT(lan_scan_list(s, room, 4), 1);
    lan_host_close(hidden);

    /* A host that is gone disappears from the list. */
    lan_host_close(host);
    host = NULL;
    for (i = 0; i < 12; i++) {
        net_skip_ms(500);
        lan_scan_poll(s);
        plat_sleep_ms(1);
    }
    CHECK_INT(lan_scan_list(s, room, 4), 0);
    lan_scan_close(s);
    tear_down();
}

static void own_addresses_make_sense(void)
{
    char out[8][16];
    int n = lan_local_addresses(out, 8), i, k;
    CHECK(n >= 0 && n <= 8);
    for (i = 0; i < n; i++) {
        uint32_t ip;
        CHECK_INT(net_parse_ip(out[i], &ip), 0);
        CHECK(ip >> 24 != 127);
        for (k = 0; k < i; k++)
            CHECK(strcmp(out[i], out[k]) != 0);
        printf("       address %d: %s\n", i + 1, out[i]);
    }
    CHECK(lan_local_addresses(out, 1) <= 1);
    CHECK_INT(lan_local_addresses(out, 0), 0);
}

int main(void)
{
    if (lan_init() != 0) {
        printf("no network\n");
        return 1;
    }
    RUN(joining_and_choosing_seats);
    RUN(equal_names_are_told_apart);
    RUN(ready_and_chat);
    RUN(the_host_changes_the_lobby);
    RUN(leaving_the_lobby_frees_the_seat);
    RUN(closing_the_host_says_why);
    RUN(a_whole_game);
    RUN(a_running_game_admits_nobody_new);
    RUN(a_dropped_player_comes_back);
    RUN(a_ticket_beats_a_stale_connection);
    RUN(ending_a_game_releases_absent_players);
    RUN(slow_applications_lose_nothing);
    RUN(silence_ends_a_connection);
    RUN(our_own_absence_is_forgiven);
    RUN(bad_addresses_are_explained);
    RUN(a_failed_connection_is_explained);
    RUN(host_names_work_too);
    RUN(a_taken_port_is_skipped);
    RUN(scanning_finds_the_host);
    RUN(own_addresses_make_sense);
    lan_shutdown();
    return CHECK_REPORT("lan");
}
