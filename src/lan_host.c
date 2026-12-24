/* lan_host.c - the hosting side of LAN play.
 *
 * Every connection is hostile until proven otherwise: it has a few seconds to
 * introduce itself, its buffers are capped, and it can only ever act for the
 * seat it was given, because requests do not name one.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lan.h"
#include "net.h"
#include "plat.h"
#include "proto.h"
#include "text.h"

#define STRANGERS       8     /* connections without a seat                 */
#define PEERS           (LUDO_SEATS + STRANGERS)
#define HELLO_MS        5000  /* to introduce oneself                       */
#define LEAVE_MS        1500  /* to pick up our goodbye                     */
#define CLOSE_WAIT_MS   300   /* the same, when the whole host closes       */
#define ACCEPTS_PER_POLL 16
#define FRAMES_PER_POLL 16    /* per connection, so that all get their turn */
#define PROBES_PER_POLL 16
#define QUEUE_RESERVE   8     /* a message makes at most 2 events, and the
                                 application may kick 4 seats in between    */
#define CHAT_BURST      5
#define CHAT_REFILL_MS  1500

typedef enum {
    PEER_FREE,
    PEER_STRANGER, /* connected, no HELLO yet                          */
    PEER_SEATED,
    PEER_LEAVING   /* told to go; waiting for it to read that and close */
} PeerState;

typedef struct {
    PeerState state;
    Link link;
    uint32_t ip;
    int seat;
    uint64_t since_ms;  /* when the state was entered */
    int chat_left;
    uint64_t chat_ms;
} Peer;

struct LanHost {
    Lobby lobby;
    NetSock tcp, udp;
    uint16_t port;
    uint32_t id; /* tells scanners that several answers are one host */
    Peer peer[PEERS];
    uint8_t ticket[LUDO_SEATS][LAN_TICKET]; /* all zero = none issued */
    EventQueue queue;
};

int lan_init(void)
{
    return net_init();
}

void lan_shutdown(void)
{
    net_shutdown();
}

/* ---- sending ---------------------------------------------------------- */

static Msg new_msg(MsgType type)
{
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = (uint8_t)type;
    return m;
}

static void broadcast(LanHost *h, const Msg *m)
{
    int i;
    for (i = 0; i < PEERS; i++)
        if (h->peer[i].state == PEER_SEATED)
            link_send(&h->peer[i].link, m);
}

static void broadcast_lobby(LanHost *h)
{
    Msg m = new_msg(MSG_LOBBY);
    m.lobby = h->lobby;
    broadcast(h, &m);
}

/* ---- seats ------------------------------------------------------------ */

static Peer *peer_at(LanHost *h, int seat)
{
    int i;
    for (i = 0; i < PEERS; i++)
        if (h->peer[i].state == PEER_SEATED && h->peer[i].seat == seat)
            return &h->peer[i];
    return NULL;
}

static void open_seat(LanHost *h, int seat)
{
    Seat *s = &h->lobby.seat[seat];
    s->kind = SEAT_OPEN;
    s->online = 0;
    s->ready = 0;
    s->name[0] = '\0';
    memset(h->ticket[seat], 0, LAN_TICKET);
}

/* Show a connection the door, with a last message it can still read. */
static void send_off(Peer *p, MsgType type, const char *why)
{
    Msg m = new_msg(type);
    text_clean(m.text, sizeof m.text, why);
    link_send(&p->link, &m);
    link_finish(&p->link);
    p->state = PEER_LEAVING;
    p->since_ms = net_now_ms();
    p->seat = -1;
}

/* The player in `seat` is gone. In the lobby the seat opens up again; during a
 * game it is kept for them. */
static void seat_lost(LanHost *h, int seat)
{
    Seat *s = &h->lobby.seat[seat];
    text_copy(queue_push(&h->queue, LAN_LEFT, seat)->text, LAN_CHAT_CAP,
              s->name);
    if (h->lobby.playing)
        s->online = 0;
    else
        open_seat(h, seat);
}

/* The application may close or reassign seats at any time; their players must
 * go, and their tickets must not bring them back. */
static void enforce_seats(LanHost *h)
{
    int i;
    for (i = 0; i < PEERS; i++) {
        Peer *p = &h->peer[i];
        if (p->state == PEER_SEATED &&
            h->lobby.seat[p->seat].kind != SEAT_REMOTE)
            send_off(p, MSG_BYE, "The host gave your seat away");
    }
    for (i = 0; i < LUDO_SEATS; i++)
        if (h->lobby.seat[i].kind != SEAT_REMOTE)
            memset(h->ticket[i], 0, LAN_TICKET);
}

static int name_taken(const LanHost *h, const char *name)
{
    int i;
    for (i = 0; i < LUDO_SEATS; i++) {
        const Seat *s = &h->lobby.seat[i];
        if (s->kind != SEAT_CLOSED && s->kind != SEAT_OPEN &&
            strcmp(s->name, name) == 0)
            return 1;
    }
    return 0;
}

/* "Sam" becomes "Sam 2" when there already is a Sam. */
static void unique_name(const LanHost *h, const char *wanted,
                        char out[NAME_CAP])
{
    char base[NAME_CAP - 2]; /* leaves room for " 2" */
    unsigned n;
    text_clean(base, sizeof base, wanted);
    text_copy(out, NAME_CAP, wanted);
    for (n = 2; name_taken(h, out); n++) /* ends: there are only 4 seats */
        snprintf(out, NAME_CAP, "%s %u", base, n % 10);
}

static int pick_seat(const LanHost *h, int want)
{
    int i;
    if (want >= 0 && h->lobby.seat[want].kind == SEAT_OPEN)
        return want;
    for (i = 0; i < LUDO_SEATS; i++)
        if (h->lobby.seat[i].kind == SEAT_OPEN)
            return i;
    return -1;
}

static int seat_of_ticket(const LanHost *h, const uint8_t *ticket)
{
    int i;
    if (ticket_is_empty(ticket))
        return -1;
    for (i = 0; i < LUDO_SEATS; i++)
        if (memcmp(h->ticket[i], ticket, LAN_TICKET) == 0)
            return i;
    return -1;
}

/* ---- introductions ---------------------------------------------------- */

static void welcome(LanHost *h, Peer *p, int seat)
{
    Msg m = new_msg(MSG_WELCOME);

    p->state = PEER_SEATED;
    p->seat = seat;
    p->since_ms = net_now_ms();
    p->chat_left = CHAT_BURST;
    p->chat_ms = p->since_ms;
    m.seat = seat;
    memcpy(m.ticket, h->ticket[seat], LAN_TICKET);
    m.lobby = h->lobby;
    link_send(&p->link, &m);
    broadcast_lobby(h);
}

static void take_seat(LanHost *h, Peer *p, int seat, const char *name)
{
    Seat *s = &h->lobby.seat[seat];
    char unique[NAME_CAP];

    unique_name(h, name, unique);
    text_copy(s->name, sizeof s->name, unique);
    s->kind = SEAT_REMOTE;
    s->online = 1;
    s->ready = 0;
    plat_entropy(h->ticket[seat], LAN_TICKET);
    text_copy(queue_push(&h->queue, LAN_JOINED, seat)->text, LAN_CHAT_CAP,
              s->name);
    welcome(h, p, seat);
}

static void return_to_seat(LanHost *h, Peer *p, int seat)
{
    Seat *s = &h->lobby.seat[seat];
    s->online = 1;
    text_copy(queue_push(&h->queue, LAN_RETURNED, seat)->text, LAN_CHAT_CAP,
              s->name);
    welcome(h, p, seat);
}

static void meet(LanHost *h, Peer *p, const Msg *hello)
{
    int seat = seat_of_ticket(h, hello->ticket);
    int want = hello->seat;

    if (hello->version != LAN_PROTOCOL) {
        char why[LAN_CHAT_CAP];
        snprintf(why, sizeof why, "The host runs a%s version of CLudo. "
                 "Please use the same version on both devices.",
                 hello->version < LAN_PROTOCOL ? " newer" : "n older");
        send_off(p, MSG_REFUSE, why);
        return;
    }
    if (seat >= 0) {
        /* The same player on a new connection. The old one may still look
         * alive, for instance when the Wi-Fi dropped without a word. */
        Peer *old = peer_at(h, seat);
        if (old) {
            if (!h->lobby.playing)
                seat_lost(h, seat);
            send_off(old, MSG_BYE, "You joined again from elsewhere");
        }
        if (h->lobby.playing) {
            return_to_seat(h, p, seat);
            return;
        }
        want = seat;
    }
    if (h->lobby.playing) {
        send_off(p, MSG_REFUSE, "A game is already running in this room");
        return;
    }
    seat = pick_seat(h, want);
    if (seat < 0)
        send_off(p, MSG_REFUSE, "The room is full");
    else
        take_seat(h, p, seat, hello->text);
}

/* ---- requests --------------------------------------------------------- */

static int may_chat(Peer *p)
{
    const uint64_t now = net_now_ms();
    while (p->chat_left < CHAT_BURST && now - p->chat_ms >= CHAT_REFILL_MS) {
        p->chat_left++;
        p->chat_ms += CHAT_REFILL_MS;
    }
    if (p->chat_left == 0)
        return 0;
    if (p->chat_left == CHAT_BURST)
        p->chat_ms = now;
    p->chat_left--;
    return 1;
}

static void relay_chat(LanHost *h, Peer *p, const char *text)
{
    if (!text[0] || !may_chat(p))
        return;
    text_copy(queue_push(&h->queue, LAN_CHAT, p->seat)->text, LAN_CHAT_CAP,
              text);
    lan_host_chat(h, p->seat, text);
}

/* Returns -1 if the message is one a seated client never sends. Requests that
 * merely crossed with a change of ours are ignored instead. */
static int serve(LanHost *h, Peer *p, const Msg *m)
{
    const int playing = h->lobby.playing;
    switch (m->type) {
    case MSG_ASK_READY:
        if (!playing) {
            h->lobby.seat[p->seat].ready = m->on;
            queue_push(&h->queue, LAN_READY, p->seat);
            broadcast_lobby(h);
        }
        return 0;
    case MSG_ASK_ROLL:
        if (playing)
            queue_push(&h->queue, LAN_WANT_ROLL, p->seat);
        return 0;
    case MSG_ASK_MOVE:
        if (playing)
            queue_push(&h->queue, LAN_WANT_MOVE, p->seat)->token = m->token;
        return 0;
    case MSG_ASK_SYNC:
        if (playing)
            queue_push(&h->queue, LAN_WANT_SYNC, p->seat);
        return 0;
    case MSG_SAY:
        relay_chat(h, p, m->text);
        return 0;
    case MSG_PING:
    case MSG_PONG:
        return 0;
    default: /* MSG_BYE ends the connection the same way */
        return -1;
    }
}

/* ---- connections ------------------------------------------------------ */

static void drop(LanHost *h, Peer *p)
{
    const int seat = p->state == PEER_SEATED ? p->seat : -1;
    link_close(&p->link);
    p->state = PEER_FREE;
    if (seat >= 0) {
        seat_lost(h, seat);
        broadcast_lobby(h);
    }
}

static void poll_stranger(LanHost *h, Peer *p)
{
    Msg m;
    int got = link_next(&p->link, &m);
    if (got > 0 && m.type == MSG_HELLO)
        meet(h, p, &m);
    else if (got != 0 || p->link.ended ||
             net_now_ms() - p->since_ms > HELLO_MS)
        drop(h, p);
}

static void poll_seated(LanHost *h, Peer *p)
{
    Msg m;
    int got = 1, n;

    for (n = 0; n < FRAMES_PER_POLL && got > 0; n++) {
        if (queue_room(&h->queue) < QUEUE_RESERVE) {
            /* The application is busy. Leave everything where it is; TCP will
             * slow the sender down and no request is lost. */
            link_excuse(&p->link);
            link_beat(&p->link);
            return;
        }
        got = link_next(&p->link, &m);
        if (got > 0 && serve(h, p, &m) != 0)
            got = -1;
    }
    if (got < 0 || (got == 0 && p->link.ended) || p->link.choked ||
        link_beat(&p->link) != 0)
        drop(h, p);
}

static void poll_peer(LanHost *h, Peer *p)
{
    switch (p->state) {
    case PEER_STRANGER:
        if (queue_room(&h->queue) >= QUEUE_RESERVE)
            poll_stranger(h, p);
        break;
    case PEER_SEATED:
        poll_seated(h, p);
        break;
    case PEER_LEAVING:
        if (link_drained(&p->link) || net_now_ms() - p->since_ms > LEAVE_MS)
            drop(h, p);
        break;
    default:
        break;
    }
}

/* Make room for a newcomer when all places for strangers are taken: the
 * longest waiting one of the address that holds the most places has to go. One
 * machine opening connections in a loop then only ever hurts itself. */
static Peer *evict_stranger(LanHost *h)
{
    Peer *victim = NULL;
    int most = 0, i, k;
    for (i = 0; i < PEERS; i++) {
        Peer *p = &h->peer[i];
        int same = 0;
        if (p->state == PEER_FREE || p->state == PEER_SEATED)
            continue;
        for (k = 0; k < PEERS; k++)
            if (h->peer[k].state != PEER_FREE &&
                h->peer[k].state != PEER_SEATED && h->peer[k].ip == p->ip)
                same++;
        if (same > most ||
            (same == most && victim && p->since_ms < victim->since_ms)) {
            most = same;
            victim = p;
        }
    }
    if (victim)
        drop(h, victim);
    return victim;
}

static Peer *place_for_stranger(LanHost *h)
{
    Peer *spare = NULL;
    int strangers = 0, i;
    for (i = 0; i < PEERS; i++) {
        if (h->peer[i].state == PEER_FREE)
            spare = &h->peer[i];
        else if (h->peer[i].state != PEER_SEATED)
            strangers++;
    }
    return strangers < STRANGERS && spare ? spare : evict_stranger(h);
}

static void accept_strangers(LanHost *h)
{
    int n;
    for (n = 0; n < ACCEPTS_PER_POLL; n++) {
        NetAddr from;
        NetSock s = net_tcp_accept(h->tcp, &from);
        Peer *p;
        if (s == NET_NONE)
            return;
        p = place_for_stranger(h);
        if (!p) {
            net_close(&s);
            return;
        }
        p->state = PEER_STRANGER;
        p->seat = -1;
        p->ip = from.ip;
        p->since_ms = net_now_ms();
        link_open(&p->link, s);
        /* Usually its HELLO is here already: read it before the next
         * newcomer can push this one out. */
        poll_peer(h, p);
    }
}

/* ---- being found ------------------------------------------------------ */

static void answer_probes(LanHost *h)
{
    uint8_t buf[2 * PROBE_SIZE];
    Answer a;
    int n, i;

    if (h->udp == NET_NONE)
        return;
    memset(&a, 0, sizeof a);
    a.id = h->id;
    a.playing = h->lobby.playing;
    text_copy(a.room, sizeof a.room, h->lobby.room);
    text_copy(a.host, sizeof a.host, "Host");
    for (i = LUDO_SEATS - 1; i >= 0; i--) {
        const Seat *s = &h->lobby.seat[i];
        a.seats += s->kind != SEAT_CLOSED;
        a.players += s->kind != SEAT_CLOSED && s->kind != SEAT_OPEN;
        if (s->kind == SEAT_LOCAL)
            text_copy(a.host, sizeof a.host, s->name);
    }
    for (n = 0; n < PROBES_PER_POLL; n++) {
        NetAddr from;
        int len = net_udp_recv(h->udp, &from, buf, sizeof buf);
        if (len == 0)
            return;
        if (len > 0 && probe_decode(buf, len, &a.nonce) == 0) {
            uint8_t out[PROBE_SIZE];
            net_udp_send(h->udp, from, out, answer_encode(&a, out));
        }
    }
}

/* ---- interface -------------------------------------------------------- */

static int listen_somewhere(LanHost *h, uint16_t port, char *err, int errcap)
{
    unsigned first = port ? port : LAN_PORT;
    unsigned p;
    for (p = first; p < first + LAN_PORT_TRIES && p <= 65535; p++) {
        h->tcp = net_tcp_listen((uint16_t)p);
        if (h->tcp != NET_NONE) {
            h->port = (uint16_t)p;
            return 0;
        }
    }
    snprintf(err, (size_t)errcap, "Ports %u to %u are all in use on this "
             "computer", first, p - 1);
    return -1;
}

LanHost *lan_host_open(const Lobby *lobby, uint16_t port, int discoverable,
                       char *err, int errcap)
{
    LanHost *h = calloc(1, sizeof *h);
    int i;

    if (!h) {
        snprintf(err, (size_t)errcap, "Out of memory");
        return NULL;
    }
    h->tcp = h->udp = NET_NONE;
    if (listen_somewhere(h, port, err, errcap) != 0) {
        free(h);
        return NULL;
    }
    /* Without the UDP port the game can still be joined by address. */
    if (discoverable)
        h->udp = net_udp_open(h->port);
    plat_entropy(&h->id, sizeof h->id);
    h->lobby = *lobby;
    h->lobby.playing = 0;
    for (i = 0; i < LUDO_SEATS; i++)
        if (h->lobby.seat[i].kind == SEAT_REMOTE)
            open_seat(h, i); /* nobody is connected yet */
    return h;
}

static int still_leaving(LanHost *h)
{
    int i, count = 0;
    for (i = 0; i < PEERS; i++)
        if (h->peer[i].state == PEER_LEAVING) {
            if (link_drained(&h->peer[i].link))
                drop(h, &h->peer[i]);
            else
                count++;
        }
    return count;
}

void lan_host_close(LanHost *h)
{
    uint64_t until;
    int i;

    if (!h)
        return;
    net_close(&h->tcp);
    net_close(&h->udp);
    for (i = 0; i < PEERS; i++)
        if (h->peer[i].state == PEER_SEATED)
            send_off(&h->peer[i], MSG_BYE, "The host closed the game");
    until = plat_now_ms() + CLOSE_WAIT_MS;
    while (still_leaving(h) && plat_now_ms() < until)
        plat_sleep_ms(5);
    for (i = 0; i < PEERS; i++)
        if (h->peer[i].state != PEER_FREE)
            link_close(&h->peer[i].link);
    free(h);
}

void lan_host_poll(LanHost *h)
{
    int i;
    enforce_seats(h);
    for (i = 0; i < PEERS; i++)
        poll_peer(h, &h->peer[i]);
    accept_strangers(h);
    answer_probes(h);
}

int lan_host_event(LanHost *h, LanEvent *ev)
{
    return queue_pop(&h->queue, ev);
}

uint16_t lan_host_port(const LanHost *h)
{
    return h->port;
}

Lobby *lan_host_lobby(LanHost *h)
{
    return &h->lobby;
}

void lan_host_publish(LanHost *h)
{
    enforce_seats(h);
    broadcast_lobby(h);
}

void lan_host_kick(LanHost *h, int seat, const char *reason)
{
    Peer *p;
    if (seat < 0 || seat >= LUDO_SEATS)
        return;
    p = peer_at(h, seat);
    memset(h->ticket[seat], 0, LAN_TICKET); /* no way back in */
    if (!p)
        return;
    send_off(p, MSG_BYE, reason && *reason ? reason
                                           : "The host removed you");
    seat_lost(h, seat);
    broadcast_lobby(h);
}

void lan_host_start(LanHost *h, const LudoGame *g)
{
    Msg m = new_msg(MSG_START);
    h->lobby.playing = 1;
    lan_host_publish(h);
    m.game = *g;
    broadcast(h, &m);
}

void lan_host_end(LanHost *h)
{
    Msg m = new_msg(MSG_END);
    int i;
    h->lobby.playing = 0;
    for (i = 0; i < LUDO_SEATS; i++) {
        Seat *s = &h->lobby.seat[i];
        if (s->kind != SEAT_REMOTE)
            continue;
        s->ready = 0;
        if (!s->online)
            open_seat(h, i); /* the lobby holds no seats for the absent */
    }
    lan_host_publish(h);
    broadcast(h, &m);
}

void lan_host_roll(LanHost *h, int seat, int die, uint32_t hash)
{
    Msg m = new_msg(MSG_ROLL);
    m.seat = seat;
    m.die = die;
    m.hash = hash;
    broadcast(h, &m);
}

void lan_host_move(LanHost *h, int seat, int token, uint32_t hash)
{
    Msg m = new_msg(MSG_MOVE);
    m.seat = seat;
    m.token = token;
    m.hash = hash;
    broadcast(h, &m);
}

void lan_host_sync(LanHost *h, int seat, const LudoGame *g)
{
    Msg m = new_msg(MSG_SYNC);
    Peer *p;
    m.game = *g;
    if (seat < 0)
        broadcast(h, &m);
    else if ((p = peer_at(h, seat)) != NULL)
        link_send(&p->link, &m);
}

void lan_host_chat(LanHost *h, int seat, const char *text)
{
    Msg m = new_msg(MSG_CHAT);
    m.seat = seat;
    if (seat >= 0 && seat < LUDO_SEATS &&
        text_clean(m.text, sizeof m.text, text) > 0)
        broadcast(h, &m);
}
