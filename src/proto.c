/* proto.c - LAN messages, the link that carries them and the event queue. */
#include <string.h>

#include "ai.h"
#include "proto.h"
#include "text.h"

#define MAGIC        0x434C5544u /* "CLUD" */
#define KIND_PROBE   '?'
#define KIND_ANSWER  '!'
#define NO_SEAT      0xFF
#define STALL_MS     1000

/* ---- writing ---------------------------------------------------------- */

/* Overflow cannot happen for well-formed messages; it is still checked, so a
 * mistake here can only produce a short frame, never memory corruption. */
typedef struct { uint8_t *at, *end; } Writer;

static void put_u8(Writer *w, unsigned v)
{
    if (w->at < w->end)
        *w->at++ = (uint8_t)v;
}

static void put_u32(Writer *w, uint32_t v)
{
    put_u8(w, v >> 24);
    put_u8(w, v >> 16 & 255);
    put_u8(w, v >> 8 & 255);
    put_u8(w, v & 255);
}

static void put_bytes(Writer *w, const void *data, size_t len)
{
    if (len <= (size_t)(w->end - w->at)) {
        memcpy(w->at, data, len);
        w->at += len;
    }
}

static void put_text(Writer *w, const char *s)
{
    size_t len = strlen(s);
    if (len > 255)
        len = 255;
    put_u8(w, (unsigned)len);
    put_bytes(w, s, len);
}

static void put_rules(Writer *w, const LudoRules *r)
{
    put_u8(w, r->release_on_one);
    put_u8(w, r->safe_stars);
    put_u8(w, r->blocks);
    put_u8(w, r->bonus_capture);
    put_u8(w, r->bonus_home);
    put_u8(w, r->three_sixes);
    put_u8(w, r->capture_to_enter);
    put_u8(w, r->teams);
    put_u8(w, r->tokens_to_win);
    put_u8(w, r->start_out);
}

static void put_lobby(Writer *w, const Lobby *l)
{
    int i;
    put_text(w, l->room);
    put_rules(w, &l->rules);
    put_u8(w, l->turn_secs);
    put_u8(w, l->playing);
    for (i = 0; i < LUDO_SEATS; i++) {
        put_u8(w, l->seat[i].kind);
        put_u8(w, l->seat[i].level);
        put_u8(w, l->seat[i].online);
        put_u8(w, l->seat[i].ready);
        put_text(w, l->seat[i].name);
    }
}

static void put_game(Writer *w, const LudoGame *g)
{
    int i, t;
    put_rules(w, &g->rules);
    put_u8(w, g->ranked);
    put_u8(w, g->turn);
    put_u8(w, g->phase);
    put_u8(w, g->die);
    put_u8(w, g->sixes);
    put_u32(w, g->turn_no);
    for (i = 0; i < LUDO_SEATS; i++) {
        const LudoSeatStats *st = &g->stats[i];
        put_u8(w, g->seated[i]);
        for (t = 0; t < LUDO_TOKENS; t++)
            put_u8(w, (uint8_t)g->pos[i][t]);
        put_u8(w, g->has_captured[i]);
        put_u8(w, g->rank[i]);
        put_u32(w, st->rolls);
        put_u32(w, st->sixes);
        put_u32(w, st->captures);
        put_u32(w, st->losses);
        put_u32(w, st->steps);
    }
}

/* ---- reading ---------------------------------------------------------- */

/* Reads past the end yield zeros and set `bad`, which is checked once. */
typedef struct { const uint8_t *at, *end; int bad; } Reader;

static unsigned get_u8(Reader *r)
{
    if (r->at < r->end)
        return *r->at++;
    r->bad = 1;
    return 0;
}

static uint32_t get_u32(Reader *r)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < 4; i++)
        v = v << 8 | get_u8(r);
    return v;
}

static void get_bytes(Reader *r, void *out, size_t len)
{
    if (len > (size_t)(r->end - r->at)) {
        r->bad = 1;
        memset(out, 0, len);
        return;
    }
    memcpy(out, r->at, len);
    r->at += len;
}

/* A value that must be below limit; anything else spoils the message. */
static int get_below(Reader *r, unsigned limit)
{
    unsigned v = get_u8(r);
    if (v < limit)
        return (int)v;
    r->bad = 1;
    return 0;
}

static void get_text(Reader *r, char *out, size_t cap)
{
    char raw[256];
    size_t len = get_u8(r);
    get_bytes(r, raw, len);
    raw[len] = '\0'; /* len <= 255 */
    text_clean(out, cap, raw);
}

static void get_name(Reader *r, char *out, size_t cap, const char *fallback)
{
    get_text(r, out, cap);
    if (!out[0])
        text_copy(out, cap, fallback);
}

static void get_rules(Reader *r, LudoRules *out)
{
    out->release_on_one = (uint8_t)get_u8(r);
    out->safe_stars = (uint8_t)get_u8(r);
    out->blocks = (uint8_t)get_u8(r);
    out->bonus_capture = (uint8_t)get_u8(r);
    out->bonus_home = (uint8_t)get_u8(r);
    out->three_sixes = (uint8_t)get_u8(r);
    out->capture_to_enter = (uint8_t)get_u8(r);
    out->teams = (uint8_t)get_u8(r);
    out->tokens_to_win = (uint8_t)get_u8(r);
    out->start_out = (uint8_t)get_u8(r);
}

static void get_lobby(Reader *r, Lobby *l)
{
    int i;
    get_name(r, l->room, sizeof l->room, "Ludo");
    get_rules(r, &l->rules);
    ludo_rules_clamp(&l->rules);
    l->turn_secs = (uint8_t)get_u8(r);
    l->playing = get_u8(r) != 0;
    for (i = 0; i < LUDO_SEATS; i++) {
        Seat *s = &l->seat[i];
        s->kind = (uint8_t)get_below(r, SEAT_KINDS);
        s->level = (uint8_t)get_below(r, AI_LEVELS);
        s->online = get_u8(r) != 0;
        s->ready = get_u8(r) != 0;
        if (s->kind == SEAT_CLOSED || s->kind == SEAT_OPEN)
            get_text(r, s->name, sizeof s->name);
        else
            get_name(r, s->name, sizeof s->name, "Player");
    }
}

static void get_game(Reader *r, LudoGame *g)
{
    int i, t;
    get_rules(r, &g->rules);
    g->ranked = (uint8_t)get_u8(r);
    g->turn = (uint8_t)get_u8(r);
    g->phase = (uint8_t)get_u8(r);
    g->die = (uint8_t)get_u8(r);
    g->sixes = (uint8_t)get_u8(r);
    g->turn_no = get_u32(r);
    for (i = 0; i < LUDO_SEATS; i++) {
        LudoSeatStats *st = &g->stats[i];
        g->seated[i] = (uint8_t)get_u8(r);
        for (t = 0; t < LUDO_TOKENS; t++) {
            unsigned v = get_u8(r);
            g->pos[i][t] = (int8_t)(v < 128 ? (int)v : (int)v - 256);
        }
        g->has_captured[i] = (uint8_t)get_u8(r);
        g->rank[i] = (uint8_t)get_u8(r);
        st->rolls = get_u32(r);
        st->sixes = get_u32(r);
        st->captures = get_u32(r);
        st->losses = get_u32(r);
        st->steps = get_u32(r);
    }
    if (!r->bad && !ludo_valid(g))
        r->bad = 1;
}

/* ---- messages --------------------------------------------------------- */

int msg_encode(const Msg *m, uint8_t out[FRAME_MAX])
{
    Writer w;
    int body;
    w.at = out + FRAME_HEAD;
    w.end = out + FRAME_MAX;

    put_u8(&w, m->type);
    switch (m->type) {
    case MSG_HELLO:
        put_u32(&w, MAGIC);
        put_u8(&w, m->version);
        put_u8(&w, m->seat < 0 ? NO_SEAT : (unsigned)m->seat);
        put_bytes(&w, m->ticket, LAN_TICKET);
        put_text(&w, m->text);
        break;
    case MSG_ASK_READY:
        put_u8(&w, m->on);
        break;
    case MSG_ASK_MOVE:
        put_u8(&w, (unsigned)m->token);
        break;
    case MSG_WELCOME:
        put_u8(&w, (unsigned)m->seat);
        put_bytes(&w, m->ticket, LAN_TICKET);
        put_lobby(&w, &m->lobby);
        break;
    case MSG_LOBBY:
        put_lobby(&w, &m->lobby);
        break;
    case MSG_START:
    case MSG_SYNC:
        put_game(&w, &m->game);
        break;
    case MSG_ROLL:
        put_u8(&w, (unsigned)m->seat);
        put_u8(&w, (unsigned)m->die);
        put_u32(&w, m->hash);
        break;
    case MSG_MOVE:
        put_u8(&w, (unsigned)m->seat);
        put_u8(&w, (unsigned)m->token);
        put_u32(&w, m->hash);
        break;
    case MSG_CHAT:
        put_u8(&w, (unsigned)m->seat);
        put_text(&w, m->text);
        break;
    case MSG_SAY:
    case MSG_REFUSE:
    case MSG_BYE:
        put_text(&w, m->text);
        break;
    case MSG_PING:
    case MSG_PONG:
        put_u32(&w, m->stamp);
        break;
    default: /* the remaining types have no fields */
        break;
    }
    body = (int)(w.at - out) - FRAME_HEAD;
    out[0] = (uint8_t)(body >> 8);
    out[1] = (uint8_t)(body & 255);
    return FRAME_HEAD + body;
}

int msg_frame(const uint8_t *buf, int len)
{
    int body;
    if (len >= 1 && buf[0] > BODY_MAX >> 8)
        return -1;
    if (len < FRAME_HEAD)
        return 0;
    body = buf[0] << 8 | buf[1];
    if (body < 1 || body > BODY_MAX)
        return -1;
    return len >= FRAME_HEAD + body ? FRAME_HEAD + body : 0;
}

static void get_hello(Reader *r, Msg *m)
{
    unsigned seat;
    if (get_u32(r) != MAGIC)
        r->bad = 1;
    m->version = (uint8_t)get_u8(r);
    if (m->version != LAN_PROTOCOL) {
        r->at = r->end; /* the rest may look different in that version */
        return;
    }
    seat = get_u8(r);
    m->seat = seat < LUDO_SEATS ? (int)seat : -1;
    get_bytes(r, m->ticket, LAN_TICKET);
    get_name(r, m->text, NAME_CAP, "Player");
}

int msg_decode(const uint8_t *body, int len, Msg *m)
{
    Reader r;
    r.at = body;
    r.end = body + (len > 0 ? len : 0);
    r.bad = 0;

    memset(m, 0, sizeof *m);
    m->type = (uint8_t)get_u8(&r);
    switch (m->type) {
    case MSG_HELLO:
        get_hello(&r, m);
        break;
    case MSG_ASK_READY:
        m->on = get_u8(&r) != 0;
        break;
    case MSG_ASK_MOVE:
        m->token = get_below(&r, LUDO_TOKENS);
        break;
    case MSG_ASK_ROLL:
    case MSG_ASK_SYNC:
    case MSG_END:
        break;
    case MSG_WELCOME:
        m->seat = get_below(&r, LUDO_SEATS);
        get_bytes(&r, m->ticket, LAN_TICKET);
        get_lobby(&r, &m->lobby);
        break;
    case MSG_LOBBY:
        get_lobby(&r, &m->lobby);
        break;
    case MSG_START:
    case MSG_SYNC:
        get_game(&r, &m->game);
        break;
    case MSG_ROLL:
        m->seat = get_below(&r, LUDO_SEATS);
        m->die = get_below(&r, 6 + 1);
        if (m->die == 0)
            r.bad = 1;
        m->hash = get_u32(&r);
        break;
    case MSG_MOVE:
        m->seat = get_below(&r, LUDO_SEATS);
        m->token = get_below(&r, LUDO_TOKENS);
        m->hash = get_u32(&r);
        break;
    case MSG_CHAT:
        m->seat = get_below(&r, LUDO_SEATS);
        get_text(&r, m->text, sizeof m->text);
        break;
    case MSG_SAY:
    case MSG_REFUSE:
    case MSG_BYE:
        get_text(&r, m->text, sizeof m->text);
        break;
    case MSG_PING:
    case MSG_PONG:
        m->stamp = get_u32(&r);
        break;
    default:
        return -1;
    }
    return r.bad || r.at != r.end ? -1 : 0;
}

int ticket_is_empty(const uint8_t ticket[LAN_TICKET])
{
    int i;
    for (i = 0; i < LAN_TICKET; i++)
        if (ticket[i])
            return 0;
    return 1;
}

/* ---- finding games ---------------------------------------------------- */

static Writer start_datagram(uint8_t out[PROBE_SIZE], unsigned kind,
                             uint32_t nonce)
{
    Writer w;
    memset(out, 0, PROBE_SIZE);
    w.at = out;
    w.end = out + PROBE_SIZE;
    put_u32(&w, MAGIC);
    put_u8(&w, kind);
    put_u8(&w, LAN_PROTOCOL);
    put_u32(&w, nonce);
    return w;
}

/* Reads the common start; returns the sender's protocol version. */
static uint8_t open_datagram(Reader *r, const uint8_t *buf, int len,
                             unsigned kind, uint32_t *nonce)
{
    uint8_t version;
    r->at = buf;
    r->end = buf + len;
    r->bad = 0;
    if (get_u32(r) != MAGIC || get_u8(r) != kind)
        r->bad = 1;
    version = (uint8_t)get_u8(r);
    *nonce = get_u32(r);
    return version;
}

int probe_encode(uint32_t nonce, uint8_t out[PROBE_SIZE])
{
    start_datagram(out, KIND_PROBE, nonce);
    return PROBE_SIZE;
}

int probe_decode(const uint8_t *buf, int len, uint32_t *nonce)
{
    Reader r;
    if (len < PROBE_SIZE)
        return -1;
    open_datagram(&r, buf, len, KIND_PROBE, nonce);
    return r.bad ? -1 : 0;
}

int answer_encode(const Answer *a, uint8_t out[PROBE_SIZE])
{
    Writer w = start_datagram(out, KIND_ANSWER, a->nonce);
    put_u32(&w, a->id);
    put_u8(&w, a->playing);
    put_u8(&w, a->players);
    put_u8(&w, a->seats);
    put_text(&w, a->room);
    put_text(&w, a->host);
    return (int)(w.at - out);
}

int answer_decode(const uint8_t *buf, int len, Answer *a)
{
    Reader r;
    memset(a, 0, sizeof *a);
    a->version = open_datagram(&r, buf, len, KIND_ANSWER, &a->nonce);
    a->id = get_u32(&r);
    a->playing = get_u8(&r) != 0;
    a->players = (uint8_t)get_below(&r, LUDO_SEATS + 1);
    a->seats = (uint8_t)get_below(&r, LUDO_SEATS + 1);
    get_name(&r, a->room, sizeof a->room, "Ludo");
    get_name(&r, a->host, sizeof a->host, "Player");
    return r.bad ? -1 : 0;
}

/* ---- link ------------------------------------------------------------- */

void link_open(Link *l, NetSock s)
{
    memset(l, 0, sizeof *l);
    l->sock = s;
    l->ping_ms = -1;
    l->heard_ms = l->beat_ms = net_now_ms();
}

void link_close(Link *l)
{
    net_close(&l->sock);
    l->rx_len = l->tx_len = 0;
}

static void link_fill(Link *l)
{
    int room = (int)sizeof l->rx - l->rx_len;
    int n;
    if (l->ended || room == 0)
        return;
    n = net_recv(l->sock, l->rx + l->rx_len, room);
    if (n > 0)
        l->rx_len += n;
    else if (n < 0)
        l->ended = 1;
}

static void answer_heartbeat(Link *l, const Msg *m)
{
    if (m->type == MSG_PING) {
        Msg pong;
        memset(&pong, 0, sizeof pong);
        pong.type = MSG_PONG;
        pong.stamp = m->stamp;
        link_send(l, &pong);
    } else if (l->waiting && m->stamp == l->stamp) {
        l->waiting = 0;
        l->ping_ms = (int)(net_now_ms() - l->pinged_ms);
    }
}

int link_next(Link *l, Msg *m)
{
    int size = msg_frame(l->rx, l->rx_len);
    int bad;
    if (size == 0) {
        link_fill(l);
        size = msg_frame(l->rx, l->rx_len);
    }
    if (size <= 0)
        return size;
    bad = msg_decode(l->rx + FRAME_HEAD, size - FRAME_HEAD, m);
    l->rx_len -= size;
    memmove(l->rx, l->rx + size, (size_t)l->rx_len);
    if (bad)
        return -1;
    /* Only whole messages count as signs of life, so dripping single bytes
     * does not keep a connection open. */
    l->heard_ms = net_now_ms();
    if (m->type == MSG_PING || m->type == MSG_PONG)
        answer_heartbeat(l, m);
    return 1;
}

void link_flush(Link *l)
{
    while (l->tx_len > 0) {
        int n = net_send(l->sock, l->tx, l->tx_len);
        if (n < 0) {
            /* Keep reading: the reason may still be on its way to us. */
            l->tx_len = 0;
            return;
        }
        if (n == 0)
            return;
        l->tx_len -= n;
        memmove(l->tx, l->tx + n, (size_t)l->tx_len);
    }
}

void link_send(Link *l, const Msg *m)
{
    uint8_t frame[FRAME_MAX];
    int len = msg_encode(m, frame);
    if (len > (int)sizeof l->tx - l->tx_len) {
        l->choked = 1;
        return;
    }
    memcpy(l->tx + l->tx_len, frame, (size_t)len);
    l->tx_len += len;
    link_flush(l);
}

int link_beat(Link *l)
{
    const uint64_t now = net_now_ms();
    const uint64_t gap = now - l->beat_ms;

    l->beat_ms = now;
    /* When this program itself stood still (a suspended laptop, a held window)
     * the other side deserves a chance to be heard first. */
    if (gap > STALL_MS)
        l->heard_ms = now - l->heard_ms > gap ? l->heard_ms + gap : now;
    link_flush(l);
    if (now - l->heard_ms > LINK_SILENCE_MS)
        return -1;
    if (l->pinged_ms == 0 || now - l->pinged_ms >= LINK_PING_MS) {
        Msg ping;
        memset(&ping, 0, sizeof ping);
        ping.type = MSG_PING;
        ping.stamp = ++l->stamp;
        l->waiting = 1;
        l->pinged_ms = now;
        link_send(l, &ping);
    }
    return 0;
}

void link_excuse(Link *l)
{
    l->heard_ms = net_now_ms();
}

void link_finish(Link *l)
{
    link_flush(l);
    net_half_close(l->sock);
}

int link_drained(Link *l)
{
    int tries;
    for (tries = 0; tries < 4 && !l->ended; tries++) {
        l->rx_len = 0;
        link_fill(l);
        if (l->rx_len == 0)
            break;
    }
    l->rx_len = 0;
    return l->ended;
}

/* ---- events ----------------------------------------------------------- */

int queue_room(const EventQueue *q)
{
    return QUEUE_MAX - q->count;
}

LanEvent *queue_push(EventQueue *q, LanEventType type, int seat)
{
    LanEvent *ev;
    if (q->count == QUEUE_MAX) /* cannot happen while callers check first */
        q->count--;
    ev = &q->item[(q->head + q->count++) % QUEUE_MAX];
    memset(ev, 0, sizeof *ev);
    ev->type = type;
    ev->seat = seat;
    return ev;
}

int queue_pop(EventQueue *q, LanEvent *out)
{
    if (!q->count)
        return 0;
    *out = q->item[q->head];
    q->head = (q->head + 1) % QUEUE_MAX;
    q->count--;
    return 1;
}
