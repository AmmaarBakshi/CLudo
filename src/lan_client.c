/* lan_client.c - the joining side of LAN play.
 *
 * The host is not trusted either: messages are checked while decoding, ones
 * that make no sense end the connection, and nothing that arrives can make the
 * application see a half-valid state.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lan.h"
#include "net.h"
#include "proto.h"
#include "text.h"

#define CONNECT_MS      6000 /* from the first packet to the welcome */
#define FRAMES_PER_POLL 64
#define QUEUE_RESERVE   2    /* a message's event, then perhaps LAN_CLOSED */
#define SHOWN_CAP       64

typedef enum {
    PH_DIAL,  /* TCP connection under way         */
    PH_HELLO, /* connected, waiting for a welcome */
    PH_IN,    /* seated                           */
    PH_OVER
} Phase;

struct LanClient {
    Phase phase;
    Link link;
    NetStatus dial;        /* outcome of the connect call itself */
    uint64_t opened_ms;
    char shown[SHOWN_CAP]; /* the address as the player knows it */
    char address[NET_ADDR_CAP];
    char name[NAME_CAP];
    int want_seat, seat;
    int in_game;
    uint8_t ticket[LAN_TICKET];
    Lobby lobby;
    EventQueue queue;
};

/* ---- opening ---------------------------------------------------------- */

/* Splits "host[:port]". 0 ok, -1 if it cannot be an address. */
static int split_address(const char *address, char *host, size_t cap,
                         uint16_t *port)
{
    const char *colon;
    size_t len;

    while (*address == ' ')
        address++;
    len = strlen(address);
    while (len > 0 && address[len - 1] == ' ')
        len--;
    colon = memchr(address, ':', len);
    *port = LAN_PORT;
    if (colon) {
        const char *p = colon + 1, *end = address + len;
        unsigned long n = 0;
        if (p == end || end - p > 5)
            return -1;
        for (; p < end; p++) {
            if (*p < '0' || *p > '9')
                return -1;
            n = n * 10 + (unsigned long)(*p - '0');
        }
        if (n < 1 || n > 65535)
            return -1;
        *port = (uint16_t)n;
        len = (size_t)(colon - address);
    }
    if (len == 0 || len >= cap)
        return -1;
    memcpy(host, address, len);
    host[len] = '\0';
    return 0;
}

/* Digits and dots only: meant as an IP address, so never ask a name server. */
static int looks_numeric(const char *host)
{
    return host[strspn(host, "0123456789.")] == '\0';
}

static int find_host(const char *address, NetAddr *to, char *shown,
                     char *err, int errcap)
{
    char host[256], clean[SHOWN_CAP - 8];

    if (split_address(address, host, sizeof host, &to->port) != 0 ||
        (looks_numeric(host) && net_parse_ip(host, &to->ip) != 0)) {
        snprintf(err, (size_t)errcap, "That is not an address. Try something "
                 "like 192.168.1.5:%d", LAN_PORT);
        return -1;
    }
    text_clean(clean, sizeof clean, host);
    snprintf(shown, SHOWN_CAP, "%s:%u", clean, (unsigned)to->port);
    if (net_resolve(host, &to->ip) != 0) {
        snprintf(err, (size_t)errcap, "Cannot find a computer called %s",
                 clean);
        return -1;
    }
    return 0;
}

LanClient *lan_client_open(const char *address, const char *name,
                           int want_seat, const uint8_t *ticket,
                           char *err, int errcap)
{
    NetAddr to;
    LanClient *c = calloc(1, sizeof *c);

    if (!c) {
        snprintf(err, (size_t)errcap, "Out of memory");
        return NULL;
    }
    if (find_host(address, &to, c->shown, err, errcap) != 0) {
        free(c);
        return NULL;
    }
    if (text_clean(c->name, sizeof c->name, name) == 0)
        text_copy(c->name, sizeof c->name, "Player");
    c->want_seat = want_seat;
    c->seat = -1;
    if (ticket)
        memcpy(c->ticket, ticket, LAN_TICKET);
    net_format(to, c->address, sizeof c->address);
    c->opened_ms = net_now_ms();
    link_open(&c->link, net_tcp_connect(to, &c->dial));
    return c;
}

/* ---- sending ---------------------------------------------------------- */

static Msg new_msg(MsgType type)
{
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = (uint8_t)type;
    return m;
}

static void ask(LanClient *c, const Msg *m)
{
    if (c->phase == PH_IN)
        link_send(&c->link, m);
}

static void say_hello(LanClient *c)
{
    Msg m = new_msg(MSG_HELLO);
    m.version = LAN_PROTOCOL;
    m.seat = c->want_seat >= 0 && c->want_seat < LUDO_SEATS ? c->want_seat
                                                            : -1;
    memcpy(m.ticket, c->ticket, LAN_TICKET);
    text_copy(m.text, sizeof m.text, c->name);
    link_send(&c->link, &m);
}

/* ---- receiving -------------------------------------------------------- */

static LanEvent *hang_up(LanClient *c, const char *why)
{
    LanEvent *ev;
    if (c->phase == PH_IN || c->phase == PH_HELLO)
        link_finish(&c->link);
    link_close(&c->link);
    c->phase = PH_OVER;
    c->in_game = 0;
    ev = queue_push(&c->queue, LAN_CLOSED, c->seat);
    text_clean(ev->text, sizeof ev->text, why);
    return ev;
}

static void hang_up_dial(LanClient *c, NetStatus status)
{
    const char *format = "%s does not answer. Check the Wi-Fi and the host's "
                         "firewall";
    char why[LAN_CHAT_CAP + SHOWN_CAP];
    if (status == NET_REFUSED)
        format = "No game is running at %s";
    else if (status == NET_UNREACHABLE)
        format = "Cannot reach %s. Are both devices on the same Wi-Fi?";
    snprintf(why, sizeof why, format, c->shown);
    hang_up(c, why);
}

static void begin_game(LanClient *c, const Msg *m)
{
    /* After rejoining, the first full state is the start for this client. */
    LanEventType type = m->type == MSG_SYNC && c->in_game ? LAN_SYNC
                                                          : LAN_START;
    c->in_game = 1;
    queue_push(&c->queue, type, c->seat)->game = m->game;
}

static void accept_welcome(LanClient *c, const Msg *m)
{
    c->phase = PH_IN;
    c->seat = m->seat;
    memcpy(c->ticket, m->ticket, LAN_TICKET);
    c->lobby = m->lobby;
    queue_push(&c->queue, LAN_WELCOME, c->seat);
}

/* Before the welcome. Returns -1 for anything a host would not say then. */
static int hear_reply(LanClient *c, const Msg *m)
{
    switch (m->type) {
    case MSG_WELCOME:
        accept_welcome(c, m);
        return 0;
    case MSG_REFUSE:
    case MSG_BYE:
        hang_up(c, m->text[0] ? m->text : "The host turned you away")->final =
            1;
        return 0;
    default:
        return -1;
    }
}

static int hear(LanClient *c, const Msg *m)
{
    LanEvent *ev;
    switch (m->type) {
    case MSG_LOBBY:
        c->lobby = m->lobby;
        queue_push(&c->queue, LAN_LOBBY, c->seat);
        return 0;
    case MSG_START:
    case MSG_SYNC:
        begin_game(c, m);
        return 0;
    case MSG_ROLL:
    case MSG_MOVE:
        if (!c->in_game)
            return 0; /* we just rejoined; the full state is on its way */
        ev = queue_push(&c->queue, m->type == MSG_ROLL ? LAN_ROLL : LAN_MOVE,
                        m->seat);
        ev->die = m->die;
        ev->token = m->token;
        ev->hash = m->hash;
        return 0;
    case MSG_END:
        if (c->in_game)
            queue_push(&c->queue, LAN_ENDED, c->seat);
        c->in_game = 0;
        return 0;
    case MSG_CHAT:
        if (m->text[0])
            text_copy(queue_push(&c->queue, LAN_CHAT, m->seat)->text,
                      LAN_CHAT_CAP, m->text);
        return 0;
    case MSG_BYE:
        hang_up(c, m->text[0] ? m->text : "The host closed the game")->final =
            1;
        return 0;
    case MSG_PING:
    case MSG_PONG:
        return 0;
    default:
        return -1;
    }
}

/* ---- polling ---------------------------------------------------------- */

static void poll_dial(LanClient *c)
{
    NetStatus status = c->dial;
    if (status == NET_PENDING)
        status = net_tcp_status(c->link.sock);
    if (status == NET_OK) {
        c->phase = PH_HELLO;
        say_hello(c);
    } else if (status != NET_PENDING ||
               net_now_ms() - c->opened_ms > CONNECT_MS) {
        hang_up_dial(c, status);
    }
}

static void lose_host(LanClient *c, int garbage)
{
    char why[LAN_CHAT_CAP + SHOWN_CAP];
    if (c->phase == PH_IN) {
        hang_up(c, garbage ? "The host sent something that makes no sense"
                           : "The connection to the host was lost");
        return;
    }
    snprintf(why, sizeof why, "%s %s", c->shown,
             garbage ? "does not talk like a CLudo game"
                     : "closed the connection");
    hang_up(c, why);
}

static void poll_link(LanClient *c)
{
    Msg m;
    int got = 1, n;

    for (n = 0; n < FRAMES_PER_POLL && got > 0; n++) {
        if (queue_room(&c->queue) < QUEUE_RESERVE) {
            /* The application has not caught up. Leave the rest where it is:
             * TCP slows the host down and no event is lost. */
            link_excuse(&c->link);
            link_beat(&c->link);
            return;
        }
        got = link_next(&c->link, &m);
        if (got > 0 &&
            (c->phase == PH_IN ? hear(c, &m) : hear_reply(c, &m)) != 0)
            got = -1;
        if (c->phase == PH_OVER)
            return;
    }
    if (got < 0)
        lose_host(c, 1);
    else if ((got == 0 && c->link.ended) || c->link.choked)
        lose_host(c, 0);
    else if (c->phase == PH_HELLO) {
        if (net_now_ms() - c->opened_ms > CONNECT_MS)
            hang_up_dial(c, NET_PENDING);
    } else if (link_beat(&c->link) != 0)
        hang_up(c, "The host stopped answering");
}

void lan_client_poll(LanClient *c)
{
    if (c->phase == PH_DIAL)
        poll_dial(c);
    if (c->phase == PH_HELLO || c->phase == PH_IN)
        poll_link(c);
}

/* ---- interface -------------------------------------------------------- */

void lan_client_close(LanClient *c)
{
    if (!c)
        return;
    if (c->phase == PH_IN || c->phase == PH_HELLO) {
        Msg m = new_msg(MSG_BYE);
        link_send(&c->link, &m);
        link_finish(&c->link);
    }
    link_close(&c->link);
    free(c);
}

int lan_client_event(LanClient *c, LanEvent *ev)
{
    return queue_pop(&c->queue, ev);
}

LanState lan_client_state(const LanClient *c)
{
    switch (c->phase) {
    case PH_DIAL:
    case PH_HELLO:
        return LAN_CONNECTING;
    case PH_IN:
        return c->in_game ? LAN_IN_GAME : LAN_IN_LOBBY;
    default:
        return LAN_OFFLINE;
    }
}

int lan_client_seat(const LanClient *c)
{
    return c->seat;
}

const uint8_t *lan_client_ticket(const LanClient *c)
{
    return c->ticket;
}

const Lobby *lan_client_lobby(const LanClient *c)
{
    return &c->lobby;
}

const char *lan_client_address(const LanClient *c)
{
    return c->address;
}

int lan_client_ping_ms(const LanClient *c)
{
    return c->link.ping_ms;
}

void lan_client_ready(LanClient *c, int ready)
{
    Msg m = new_msg(MSG_ASK_READY);
    m.on = ready != 0;
    ask(c, &m);
}

void lan_client_roll(LanClient *c)
{
    Msg m = new_msg(MSG_ASK_ROLL);
    ask(c, &m);
}

void lan_client_move(LanClient *c, int token)
{
    Msg m = new_msg(MSG_ASK_MOVE);
    m.token = token;
    if (token >= 0 && token < LUDO_TOKENS)
        ask(c, &m);
}

void lan_client_want_sync(LanClient *c)
{
    Msg m = new_msg(MSG_ASK_SYNC);
    ask(c, &m);
}

void lan_client_chat(LanClient *c, const char *text)
{
    Msg m = new_msg(MSG_SAY);
    if (text_clean(m.text, sizeof m.text, text) > 0)
        ask(c, &m);
}
