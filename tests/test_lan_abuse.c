/* test_lan_abuse.c - hostile, broken and careless peers.
 *
 * Raw sockets play the attacker. Whatever they send, the other side must keep
 * running, never block, and go on serving the honest player at seat 1.
 */
#include <stdint.h>
#include <stdlib.h>

#include "check.h"
#include "../src/lan.h"
#include "../src/net.h"
#include "../src/plat.h"
#include "../src/proto.h"
#include "../src/text.h"

#define PATIENCE_MS 4000 /* real time; only ever used up by a failure */
#define FLOOD       150

static LanHost *host;
static LanClient *friendly;
static NetAddr host_addr;
static LanEvent ev;
static uint64_t slowest_poll;

static uint32_t noise(void)
{
    static uint32_t x = 88172645u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

static uint16_t test_port(void)
{
    uint16_t r;
    plat_entropy(&r, sizeof r);
    return (uint16_t)(20000 + r % 12000);
}

/* ---- the honest side --------------------------------------------------- */

static void pump_once(void)
{
    const uint64_t before = plat_now_ms();
    if (host)
        lan_host_poll(host);
    if (plat_now_ms() - before > slowest_poll)
        slowest_poll = plat_now_ms() - before;
    if (friendly)
        lan_client_poll(friendly);
}

static void pump(int times)
{
    while (times-- > 0) {
        pump_once();
        plat_sleep_ms(1);
    }
}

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

static int client_sees(LanClient *c, LanEventType type)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    unsigned spins = 0;
    while (plat_now_ms() < until) {
        while (lan_client_event(c, &ev))
            if (ev.type == type)
                return 1;
        pump_once();
        if (c != friendly)
            lan_client_poll(c);
        if (++spins > 50)
            plat_sleep_ms(1);
    }
    return 0;
}

static LanClient *dial(const char *name)
{
    char where[NET_ADDR_CAP], err[128] = "";
    LanClient *c;
    net_format(host_addr, where, sizeof where);
    c = lan_client_open(where, name, -1, NULL, err, sizeof err);
    CHECK_STR(err, "");
    return c;
}

static void drain(void)
{
    pump(3);
    while (lan_host_event(host, &ev)) {
    }
    while (friendly && lan_client_event(friendly, &ev)) {
    }
}

static void set_up(void)
{
    char err[128];
    Lobby l;
    int i;

    memset(&l, 0, sizeof l);
    strcpy(l.room, "Fort");
    ludo_rules_classic(&l.rules);
    strcpy(l.seat[0].name, "Hanna");
    l.seat[0].kind = SEAT_LOCAL;
    for (i = 1; i < LUDO_SEATS; i++)
        l.seat[i].kind = SEAT_OPEN;
    for (i = 0; i < 5 && !host; i++)
        host = lan_host_open(&l, test_port(), 1, err, sizeof err);
    if (!host) {
        printf("cannot host: %s\n", err);
        exit(1);
    }
    host_addr.ip = NET_LOOPBACK;
    host_addr.port = lan_host_port(host);
    friendly = dial("Ada");
    CHECK(client_sees(friendly, LAN_WELCOME));
    CHECK_INT(ev.seat, 1);
    drain();
}

/* The honest player must have noticed nothing. */
static void tear_down(void)
{
    CHECK_INT(lan_host_lobby(host)->seat[1].online, 1);
    CHECK_STR(lan_host_lobby(host)->seat[1].name, "Ada");
    CHECK(lan_client_state(friendly) == LAN_IN_LOBBY ||
          lan_client_state(friendly) == LAN_IN_GAME);
    lan_client_close(friendly);
    lan_host_close(host);
    friendly = NULL;
    host = NULL;
}

static void start_game(LudoGame *g)
{
    CHECK_INT(ludo_init(g, &lan_host_lobby(host)->rules, 0xF, 0), 0);
    lan_host_start(host, g);
}

/* ---- the attacker ------------------------------------------------------ */

typedef struct {
    NetSock sock;
    uint8_t in[2 * FRAME_MAX];
    int len;
} Raw;

static NetSock raw_connect(void)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    NetStatus st;
    NetSock s = net_tcp_connect(host_addr, &st);
    while (st == NET_PENDING && plat_now_ms() < until) {
        pump_once();
        st = net_tcp_status(s);
    }
    CHECK_INT(st, NET_OK);
    return s;
}

static void raw_send(NetSock s, const void *data, int len)
{
    const uint8_t *p = data;
    int tries;
    for (tries = 0; len > 0 && tries < 1000; tries++) {
        int n = net_send(s, p, len);
        if (n < 0)
            return; /* already thrown out */
        p += n;
        len -= n;
        pump_once();
    }
}

static void raw_say(NetSock s, const Msg *m)
{
    uint8_t frame[FRAME_MAX];
    raw_send(s, frame, msg_encode(m, frame));
}

/* Reads until the host hangs up. */
static int raw_is_dropped(NetSock s)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    uint8_t buf[512];
    unsigned spins = 0;
    while (plat_now_ms() < until) {
        int n = net_recv(s, buf, sizeof buf);
        if (n < 0)
            return 1;
        pump_once();
        if (n == 0 && ++spins > 50)
            plat_sleep_ms(1);
    }
    return 0;
}

static int raw_hears(Raw *r, MsgType type, Msg *m)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    unsigned spins = 0;
    while (plat_now_ms() < until) {
        int size = msg_frame(r->in, r->len), n;
        if (size > 0) {
            int bad = msg_decode(r->in + FRAME_HEAD, size - FRAME_HEAD, m);
            r->len -= size;
            memmove(r->in, r->in + size, (size_t)r->len);
            if (bad)
                return 0;
            if (m->type == type)
                return 1;
            continue;
        }
        n = net_recv(r->sock, r->in + r->len, (int)sizeof r->in - r->len);
        if (n > 0)
            r->len += n;
        else if (n < 0)
            return 0;
        pump_once();
        if (++spins > 50)
            plat_sleep_ms(1);
    }
    return 0;
}

static Msg new_msg(MsgType type)
{
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = (uint8_t)type;
    return m;
}

static Msg hello(const char *name)
{
    Msg m = new_msg(MSG_HELLO);
    m.version = LAN_PROTOCOL;
    m.seat = -1;
    strcpy(m.text, name);
    return m;
}

/* A connection that is seated properly and turns bad afterwards. */
static NetSock raw_join(void)
{
    Raw r;
    Msg m = hello("Mallory");
    memset(&r, 0, sizeof r);
    r.sock = raw_connect();
    raw_say(r.sock, &m);
    CHECK(raw_hears(&r, MSG_WELCOME, &m));
    CHECK_INT(m.seat, 2);
    CHECK(host_sees(LAN_JOINED));
    return r.sock;
}

/* ---- strangers --------------------------------------------------------- */

static void noise_is_disconnected(void)
{
    uint8_t junk[2000];
    int round, i;
    set_up();
    for (round = 0; round < 40; round++) {
        NetSock s = raw_connect();
        for (i = 0; i < (int)sizeof junk; i++)
            junk[i] = (uint8_t)noise();
        if (round % 2)
            junk[0] = 0; /* a believable length to begin with */
        raw_send(s, junk, sizeof junk);
        CHECK(raw_is_dropped(s));
        net_close(&s);
    }
    tear_down();
}

static void oversized_frames_are_disconnected(void)
{
    static const uint8_t huge[] = {0xFF, 0xFF, MSG_HELLO},
                         over[] = {1, 1, MSG_HELLO}, none[] = {0, 0},
                         http[] = "GET / HTTP/1.1\r\n\r\n";
    NetSock s;
    set_up();
    raw_send(s = raw_connect(), huge, sizeof huge);
    CHECK(raw_is_dropped(s));
    net_close(&s);
    raw_send(s = raw_connect(), over, sizeof over);
    CHECK(raw_is_dropped(s));
    net_close(&s);
    raw_send(s = raw_connect(), none, sizeof none);
    CHECK(raw_is_dropped(s));
    net_close(&s);
    raw_send(s = raw_connect(), http, sizeof http - 1);
    CHECK(raw_is_dropped(s));
    net_close(&s);
    tear_down();
}

static void a_dripping_hello_times_out(void)
{
    uint8_t frame[FRAME_MAX], buf[8];
    Msg m = hello("Slow");
    int len = msg_encode(&m, frame), sent = 0, gone = 0, step;
    NetSock slow, silent;
    set_up();
    slow = raw_connect();
    silent = raw_connect();
    for (step = 0; step < 14 && !gone; step++) {
        if (sent < len - 1)
            raw_send(slow, frame + sent++, 1);
        net_skip_ms(500);
        pump(1);
        gone = net_recv(slow, buf, sizeof buf) < 0;
    }
    CHECK(gone);
    CHECK(step >= 9); /* it did get its five seconds */
    CHECK(raw_is_dropped(silent));
    net_close(&slow);
    net_close(&silent);
    tear_down();
}

static void a_flood_of_connections_keeps_no_one_out(void)
{
    static NetSock s[FLOOD];
    uint8_t buf[64];
    LanClient *late;
    int i, open = 0;
    set_up();
    for (i = 0; i < FLOOD; i++)
        s[i] = raw_connect();
    late = dial("Bob");
    CHECK(client_sees(late, LAN_WELCOME));
    CHECK_INT(ev.seat, 2);
    pump(5);
    for (i = 0; i < FLOOD; i++) {
        open += net_recv(s[i], buf, sizeof buf) == 0;
        net_close(&s[i]);
    }
    CHECK(open <= 8);
    lan_client_close(late);
    tear_down();
}

static void other_versions_get_a_reason(void)
{
    Raw r;
    Msg m = hello("Future");
    set_up();
    memset(&r, 0, sizeof r);
    r.sock = raw_connect();
    m.version = LAN_PROTOCOL + 1;
    raw_say(r.sock, &m);
    CHECK(raw_hears(&r, MSG_REFUSE, &m));
    CHECK(strstr(m.text, "older version") != NULL);
    CHECK(raw_is_dropped(r.sock));
    net_close(&r.sock);
    CHECK_INT(lan_host_lobby(host)->seat[2].kind, SEAT_OPEN);
    tear_down();
}

/* ---- seated but malicious ---------------------------------------------- */

static void check_expelled_by(const uint8_t *data, int len)
{
    NetSock s = raw_join();
    raw_send(s, data, len);
    CHECK(host_sees(LAN_LEFT));
    CHECK_INT(ev.seat, 2);
    CHECK(raw_is_dropped(s));
    CHECK_INT(lan_host_lobby(host)->seat[2].kind, SEAT_OPEN);
    net_close(&s);
}

static void clients_cannot_speak_for_others(void)
{
    /* A move request that also tries to name a seat. */
    static const uint8_t forged[] = {0, 3, MSG_ASK_MOVE, 0, 1},
                         bad_token[] = {0, 2, MSG_ASK_MOVE, 4};
    uint8_t frame[FRAME_MAX];
    LudoGame g;
    NetSock s;
    Msg m;
    set_up();
    check_expelled_by(forged, sizeof forged);
    check_expelled_by(bad_token, sizeof bad_token);
    m = new_msg(MSG_ROLL); /* only hosts announce outcomes */
    m.seat = 1;
    m.die = 6;
    check_expelled_by(frame, msg_encode(&m, frame));
    m = hello("Again");
    check_expelled_by(frame, msg_encode(&m, frame));

    /* Well-formed requests always count for the sender's own seat, and mean
     * nothing while no game is running. */
    s = raw_join();
    m = new_msg(MSG_ASK_ROLL);
    raw_say(s, &m);
    pump(3);
    while (lan_host_event(host, &ev))
        CHECK(ev.type != LAN_WANT_ROLL);
    start_game(&g);
    raw_say(s, &m);
    CHECK(host_sees(LAN_WANT_ROLL));
    CHECK_INT(ev.seat, 2);
    net_close(&s); /* without a goodbye */
    CHECK(host_sees(LAN_LEFT));
    CHECK_INT(lan_host_lobby(host)->seat[2].kind, SEAT_REMOTE);
    CHECK_INT(lan_host_lobby(host)->seat[2].online, 0);
    tear_down();
}

static void chat_is_rationed(void)
{
    LanClient *loud;
    int i, heard = 0;
    set_up();
    loud = dial("Loud");
    CHECK(client_sees(loud, LAN_WELCOME));
    drain();
    for (i = 0; i < 300; i++) {
        lan_client_chat(loud, "BUY NOW");
        lan_client_poll(loud);
        pump_once();
    }
    pump(5);
    while (lan_client_event(friendly, &ev))
        heard += ev.type == LAN_CHAT;
    CHECK(heard >= 5 && heard <= 8);
    CHECK_INT(lan_client_state(loud), LAN_IN_LOBBY);

    net_skip_ms(3000); /* after a pause it may speak again */
    lan_client_chat(loud, "sorry");
    CHECK(client_sees(friendly, LAN_CHAT));
    CHECK_STR(ev.text, "sorry");
    lan_client_close(loud);
    tear_down();
}

static void a_client_that_never_reads_is_dropped(void)
{
    LudoGame g;
    NetSock s;
    int i, left = 0;
    set_up();
    s = raw_join();
    start_game(&g);
    /* Only seat 2 is sent this much; the system buffers megabytes first. */
    for (i = 0; i < 400000 && !left; i++) {
        lan_host_sync(host, 2, &g);
        if (i % 64 == 0) {
            pump_once();
            while (lan_host_event(host, &ev))
                left |= ev.type == LAN_LEFT && ev.seat == 2;
        }
    }
    CHECK(left);
    net_close(&s);
    tear_down();
}

static void dripping_after_joining_is_silence(void)
{
    static const uint8_t frame[] = {0, 100};
    NetSock s;
    int step, left = 0;
    set_up();
    s = raw_join();
    raw_send(s, frame, sizeof frame);
    for (step = 0; step < 24 && !left; step++) {
        raw_send(s, "x", 1);
        net_skip_ms(500);
        pump(1);
        while (lan_host_event(host, &ev))
            left |= ev.type == LAN_LEFT && ev.seat == 2;
    }
    CHECK(left);
    CHECK(step >= 15);
    net_close(&s);
    tear_down();
}

/* Valid messages with a few wrong bytes, from strangers and seated players,
 * in the lobby and during a game. */
static void mutated_requests_never_hurt_the_host(void)
{
    static const uint8_t types[] = {
        MSG_HELLO, MSG_ASK_READY, MSG_ASK_ROLL, MSG_ASK_MOVE, MSG_ASK_SYNC,
        MSG_SAY, MSG_WELCOME, MSG_LOBBY, MSG_START, MSG_CHAT, MSG_PING,
        MSG_PONG, MSG_BYE
    };
    LudoGame g;
    int round, i;
    set_up();
    for (round = 0; round < 250; round++) {
        uint8_t out[8 * FRAME_MAX];
        NetSock s = raw_connect();
        int len = 0;
        if (round == 120)
            start_game(&g);
        if (round == 200)
            lan_host_end(host);
        if (round % 4) {
            Msg m = hello("Fuzz");
            len = msg_encode(&m, out);
        }
        for (i = 0; i < 6; i++) {
            Msg m = hello("Fuzz");
            int start = len;
            m.type = types[noise() % sizeof types];
            m.token = (int)(noise() % 4);
            m.seat = 1;
            ludo_rules_classic(&m.lobby.rules);
            ludo_init(&m.game, &m.lobby.rules, 0xF, 0);
            len += msg_encode(&m, out + len);
            if (noise() % 3 == 0)
                out[(unsigned)start + noise() % (unsigned)(len - start)] =
                    (uint8_t)noise();
        }
        raw_send(s, out, len);
        pump_once();
        net_close(&s);
        while (lan_host_event(host, &ev))
            CHECK(ev.seat >= 0 && ev.seat < LUDO_SEATS && ev.token >= 0 &&
                  ev.token < LUDO_TOKENS);
        while (lan_client_event(friendly, &ev))
            CHECK(ev.seat >= 0 && ev.seat < LUDO_SEATS);
    }
    drain();
    CHECK_INT(lan_host_lobby(host)->seat[2].kind, SEAT_OPEN);
    CHECK_INT(lan_host_lobby(host)->seat[3].kind, SEAT_OPEN);
    tear_down();
}

/* ---- hostile hosts ----------------------------------------------------- */

static NetSock trap;
static NetAddr trap_addr;

static void open_trap(void)
{
    int tries;
    trap = NET_NONE;
    trap_addr.ip = NET_LOOPBACK;
    for (tries = 0; tries < 20 && trap == NET_NONE; tries++)
        trap = net_tcp_listen(trap_addr.port = test_port());
    CHECK(trap != NET_NONE);
}

/* An unsuspecting client walks into the trap; returns our end. */
static NetSock lure(LanClient **c)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    char where[NET_ADDR_CAP], err[128];
    NetSock s = NET_NONE;
    NetAddr from;
    net_format(trap_addr, where, sizeof where);
    *c = lan_client_open(where, "Victim", -1, NULL, err, sizeof err);
    while (s == NET_NONE && plat_now_ms() < until) {
        lan_client_poll(*c);
        s = net_tcp_accept(trap, &from);
    }
    CHECK(s != NET_NONE);
    return s;
}

/* Poll the victim until the connection is over; every event must be sane. */
static int victim_survives(LanClient *c)
{
    const uint64_t until = plat_now_ms() + PATIENCE_MS;
    int closed = 0;
    while (!closed && plat_now_ms() < until) {
        lan_client_poll(c);
        while (lan_client_event(c, &ev)) {
            if (ev.type == LAN_CLOSED)
                closed = 1;
            else
                CHECK(ev.seat >= 0 && ev.seat < LUDO_SEATS);
            if (ev.type == LAN_START || ev.type == LAN_SYNC)
                CHECK(ludo_valid(&ev.game));
            if (ev.type == LAN_ROLL)
                CHECK(ev.die >= 1 && ev.die <= 6);
            CHECK(memchr(ev.text, '\0', sizeof ev.text) != NULL);
        }
    }
    return closed;
}

static void impostor_hosts_are_reported(void)
{
    static const char http[] = "HTTP/1.1 400 Bad Request\r\n\r\n";
    LanClient *c;
    NetSock s;
    open_trap();
    s = lure(&c);
    net_send(s, http, sizeof http - 1);
    CHECK(victim_survives(c));
    CHECK(strstr(ev.text, "does not talk like a CLudo game") != NULL);
    lan_client_close(c);
    net_close(&s);

    s = lure(&c);
    net_close(&s);
    CHECK(victim_survives(c));
    CHECK(strstr(ev.text, "closed the connection") != NULL);
    lan_client_close(c);
    net_close(&trap);
}

static void mutated_answers_never_hurt_a_client(void)
{
    static const uint8_t types[] = {
        MSG_WELCOME, MSG_REFUSE, MSG_LOBBY, MSG_START, MSG_ROLL, MSG_MOVE,
        MSG_SYNC, MSG_END, MSG_CHAT, MSG_PING, MSG_PONG, MSG_HELLO
    };
    int round, i;
    open_trap();
    for (round = 0; round < 250; round++) {
        uint8_t out[12 * FRAME_MAX];
        LanClient *c;
        NetSock s = lure(&c);
        int len = 0;
        for (i = 0; i < 10; i++) {
            Msg m = hello("Evil");
            int start = len;
            m.type = i == 0 && round % 8 ? MSG_WELCOME
                                         : types[noise() % sizeof types];
            m.seat = (int)(noise() % 4);
            m.die = 1 + (int)(noise() % 6);
            m.token = (int)(noise() % 4);
            strcpy(m.lobby.room, "Trap");
            ludo_rules_classic(&m.lobby.rules);
            ludo_init(&m.game, &m.lobby.rules, 0xF, 0);
            len += msg_encode(&m, out + len);
            if (i > 0 && noise() % 4 == 0)
                out[(unsigned)start + noise() % (unsigned)(len - start)] =
                    (uint8_t)noise();
        }
        net_send(s, out, len);
        net_close(&s);
        CHECK(victim_survives(c));
        lan_client_close(c);
    }
    net_close(&trap);
}

/* ---- discovery --------------------------------------------------------- */

static void only_proper_probes_are_answered(void)
{
    uint8_t probe[PROBE_SIZE], buf[2 * PROBE_SIZE];
    NetSock s = net_udp_open(0);
    NetAddr from;
    Answer a;
    int i, k, n = 0;
    set_up();
    CHECK(s != NET_NONE);
    for (i = 0; i < 50; i++) {
        for (k = 0; k < (int)sizeof buf; k++)
            buf[k] = (uint8_t)noise();
        net_udp_send(s, host_addr, buf, 1 + (int)(noise() % sizeof buf));
        pump_once();
    }
    probe_encode(99, probe);
    net_udp_send(s, host_addr, probe, PROBE_SIZE - 1); /* would amplify */
    pump(5);
    for (i = 0; i < 20; i++)
        CHECK(net_udp_recv(s, &from, buf, sizeof buf) <= 0);

    net_udp_send(s, host_addr, probe, PROBE_SIZE);
    for (i = 0; i < 200 && n <= 0; i++) {
        pump(1);
        n = net_udp_recv(s, &from, buf, sizeof buf);
    }
    CHECK(n > 0 && n <= PROBE_SIZE);
    CHECK_INT(answer_decode(buf, n, &a), 0);
    CHECK_INT(a.nonce, 99);
    CHECK_INT(a.players, 2);
    CHECK_INT(from.port, host_addr.port);
    net_close(&s);
    tear_down();
}

/* Answer the scanner's probe in some way and see what it lists. */
static int scan_with_answer(LanScan *scan, NetSock s, Answer *a,
                            uint32_t nonce_change, LanRoom *room)
{
    uint8_t buf[2 * PROBE_SIZE];
    NetAddr from;
    int i, answered = 0;
    net_skip_ms(5000); /* forget earlier answers, ask again */
    for (i = 0; i < 100 && answered < 3; i++) {
        int n;
        lan_scan_poll(scan);
        plat_sleep_ms(1);
        while ((n = net_udp_recv(s, &from, buf, sizeof buf)) != 0)
            if (n > 0 && probe_decode(buf, n, &a->nonce) == 0) {
                a->nonce ^= nonce_change;
                net_udp_send(s, from, buf, answer_encode(a, buf));
                answered++;
            }
        net_skip_ms(200);
    }
    CHECK(answered > 0);
    plat_sleep_ms(5);
    lan_scan_poll(scan);
    return lan_scan_list(scan, room, 1);
}

static void scanners_check_their_answers(void)
{
    uint16_t port = 0;
    NetSock s = NET_NONE;
    LanScan *scan;
    LanRoom room;
    Answer a;
    int tries;
    for (tries = 0; tries < 20 && s == NET_NONE; tries++)
        s = net_udp_open(port = test_port());
    CHECK(s != NET_NONE);
    scan = lan_scan_open_at(port);
    memset(&a, 0, sizeof a);
    a.id = 5;
    a.players = 1;
    a.seats = 4;
    strcpy(a.room, "\x1b[2J\x1b[31mRed");
    CHECK_INT(scan_with_answer(scan, s, &a, 1, &room), 0);
    CHECK_INT(scan_with_answer(scan, s, &a, 0, &room), 1);
    CHECK_STR(room.room, "[2J[31mRed");
    CHECK_STR(room.host, "Player");
    a.players = 200;
    CHECK_INT(scan_with_answer(scan, s, &a, 0, &room), 0);
    lan_scan_close(scan);
    net_close(&s);
}

int main(void)
{
    if (lan_init() != 0) {
        printf("no network\n");
        return 1;
    }
    RUN(noise_is_disconnected);
    RUN(oversized_frames_are_disconnected);
    RUN(a_dripping_hello_times_out);
    RUN(a_flood_of_connections_keeps_no_one_out);
    RUN(other_versions_get_a_reason);
    RUN(clients_cannot_speak_for_others);
    RUN(chat_is_rationed);
    RUN(a_client_that_never_reads_is_dropped);
    RUN(dripping_after_joining_is_silence);
    RUN(mutated_requests_never_hurt_the_host);
    RUN(impostor_hosts_are_reported);
    RUN(mutated_answers_never_hurt_a_client);
    RUN(only_proper_probes_are_answered);
    RUN(scanners_check_their_answers);
    CHECK(slowest_poll < 500); /* nobody ever made the host wait */
    lan_shutdown();
    return CHECK_REPORT("lan_abuse");
}
