/* test_proto.c - LAN messages: round trips, truncation, mutation, garbage. */
#include <stdint.h>

#include "check.h"
#include "../src/proto.h"
#include "../src/text.h"

/* Small and reproducible; the quality hardly matters here. */
static uint32_t noise(void)
{
    static uint32_t x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

static void fill_lobby(Lobby *l)
{
    memset(l, 0, sizeof *l);
    strcpy(l->room, "Friday night room for 24"); /* as long as it can be */
    ludo_rules_classic(&l->rules);
    l->turn_secs = 30;
    l->playing = 1;
    l->seat[0].kind = SEAT_LOCAL;
    strcpy(l->seat[0].name, "Host");
    l->seat[1].kind = SEAT_REMOTE;
    l->seat[1].online = 1;
    l->seat[1].ready = 1;
    strcpy(l->seat[1].name, "Zo\xC3\xAB of 16 bytes");
    l->seat[2].kind = SEAT_BOT;
    l->seat[2].level = 2;
    strcpy(l->seat[2].name, "Bot");
    l->seat[3].kind = SEAT_OPEN;
}

/* A state some way into a real game. */
static void fill_game(LudoGame *g)
{
    LudoRules rules;
    LudoEvent ev;
    int i;
    ludo_rules_classic(&rules);
    ludo_init(g, &rules, 0xF, 2);
    for (i = 0; i < 120 && g->phase != LUDO_PH_OVER; i++) {
        if (g->phase == LUDO_PH_ROLL) {
            ludo_roll(g, 1 + (int)(noise() % 6), &ev);
        } else {
            int t = 0;
            while (!(ludo_legal(g) >> t & 1u))
                t++;
            ludo_move(g, t, &ev);
        }
    }
}

static const uint8_t all_types[] = {
    MSG_HELLO, MSG_ASK_READY, MSG_ASK_ROLL, MSG_ASK_MOVE, MSG_ASK_SYNC,
    MSG_SAY, MSG_WELCOME, MSG_REFUSE, MSG_LOBBY, MSG_START, MSG_ROLL,
    MSG_MOVE, MSG_SYNC, MSG_END, MSG_CHAT, MSG_PING, MSG_PONG, MSG_BYE
};
#define TYPES ((int)(sizeof all_types))

static void fill_msg(Msg *m, uint8_t type)
{
    int i;
    memset(m, 0, sizeof *m);
    m->type = type;
    m->version = LAN_PROTOCOL;
    m->on = 1;
    m->seat = 2;
    m->die = 6;
    m->token = 3;
    m->hash = 0xDEADBEEFu;
    m->stamp = 0x01020304u;
    for (i = 0; i < LAN_TICKET; i++)
        m->ticket[i] = (uint8_t)(i * 17 + 1);
    strcpy(m->text, "Sam");
    fill_lobby(&m->lobby);
    fill_game(&m->game);
}

static int same_lobby(const Lobby *a, const Lobby *b)
{
    int i, same = strcmp(a->room, b->room) == 0 &&
                  memcmp(&a->rules, &b->rules, sizeof a->rules) == 0 &&
                  a->turn_secs == b->turn_secs && a->playing == b->playing;
    for (i = 0; i < LUDO_SEATS; i++)
        same = same && a->seat[i].kind == b->seat[i].kind &&
               a->seat[i].level == b->seat[i].level &&
               a->seat[i].online == b->seat[i].online &&
               a->seat[i].ready == b->seat[i].ready &&
               strcmp(a->seat[i].name, b->seat[i].name) == 0;
    return same;
}

static int same_game(const LudoGame *a, const LudoGame *b)
{
    return ludo_hash(a) == ludo_hash(b) && a->turn_no == b->turn_no &&
           memcmp(a->pos, b->pos, sizeof a->pos) == 0 &&
           memcmp(&a->rules, &b->rules, sizeof a->rules) == 0 &&
           memcmp(a->stats, b->stats, sizeof a->stats) == 0;
}

static void every_message_round_trips(void)
{
    int i;
    for (i = 0; i < TYPES; i++) {
        uint8_t frame[FRAME_MAX];
        Msg in, out;
        int len;
        fill_msg(&in, all_types[i]);
        len = msg_encode(&in, frame);
        CHECK(len > FRAME_HEAD && len <= FRAME_MAX);
        CHECK_INT(msg_frame(frame, len), len);
        CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), 0);
        CHECK_INT(out.type, in.type);
        switch (in.type) {
        case MSG_HELLO:
            CHECK_INT(out.version, LAN_PROTOCOL);
            CHECK_INT(out.seat, 2);
            CHECK(memcmp(out.ticket, in.ticket, LAN_TICKET) == 0);
            CHECK_STR(out.text, "Sam");
            break;
        case MSG_ASK_READY:
            CHECK_INT(out.on, 1);
            break;
        case MSG_ASK_MOVE:
            CHECK_INT(out.token, 3);
            break;
        case MSG_WELCOME:
            CHECK_INT(out.seat, 2);
            CHECK(memcmp(out.ticket, in.ticket, LAN_TICKET) == 0);
            CHECK(same_lobby(&in.lobby, &out.lobby));
            break;
        case MSG_LOBBY:
            CHECK(same_lobby(&in.lobby, &out.lobby));
            break;
        case MSG_START:
        case MSG_SYNC:
            CHECK(same_game(&in.game, &out.game));
            break;
        case MSG_ROLL:
            CHECK_INT(out.seat, 2);
            CHECK_INT(out.die, 6);
            CHECK_INT(out.hash, 0xDEADBEEFu);
            break;
        case MSG_MOVE:
            CHECK_INT(out.seat, 2);
            CHECK_INT(out.token, 3);
            CHECK_INT(out.hash, 0xDEADBEEFu);
            break;
        case MSG_CHAT:
            CHECK_INT(out.seat, 2);
            CHECK_STR(out.text, "Sam");
            break;
        case MSG_SAY:
        case MSG_REFUSE:
        case MSG_BYE:
            CHECK_STR(out.text, "Sam");
            break;
        case MSG_PING:
        case MSG_PONG:
            CHECK_INT(out.stamp, 0x01020304u);
            break;
        default:
            break;
        }
    }
}

static void largest_messages_fit(void)
{
    uint8_t frame[FRAME_MAX];
    Msg in, out;
    int i, len;
    fill_msg(&in, MSG_WELCOME);
    for (i = 0; i < LUDO_SEATS; i++) {
        in.lobby.seat[i].kind = SEAT_REMOTE;
        strcpy(in.lobby.seat[i].name, "sixteen bytes ok");
    }
    len = msg_encode(&in, frame);
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), 0);
    CHECK(same_lobby(&in.lobby, &out.lobby));

    fill_msg(&in, MSG_CHAT);
    memset(in.text, 'x', LAN_CHAT_CAP - 1);
    len = msg_encode(&in, frame);
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), 0);
    CHECK_STR(out.text, in.text);
}

/* The bytes themselves are part of the contract with other builds. */
static void layout_is_fixed(void)
{
    static const uint8_t roll[] = {0, 7, MSG_ROLL, 2, 6,
                                   0xDE, 0xAD, 0xBE, 0xEF};
    static const uint8_t hello[] = {0, 27, MSG_HELLO, 'C', 'L', 'U', 'D',
                                    LAN_PROTOCOL, 2, 1, 18, 35};
    uint8_t frame[FRAME_MAX];
    Msg m;
    fill_msg(&m, MSG_ROLL);
    CHECK_INT(msg_encode(&m, frame), sizeof roll);
    CHECK(memcmp(frame, roll, sizeof roll) == 0);
    fill_msg(&m, MSG_HELLO);
    CHECK_INT(msg_encode(&m, frame), 29);
    CHECK(memcmp(frame, hello, sizeof hello) == 0);
}

static void truncated_messages_are_refused(void)
{
    int i, cut;
    for (i = 0; i < TYPES; i++) {
        uint8_t frame[FRAME_MAX + 1];
        Msg in, out;
        int len;
        fill_msg(&in, all_types[i]);
        len = msg_encode(&in, frame);
        for (cut = 0; cut < len; cut++)
            CHECK_INT(msg_frame(frame, cut), 0);
        for (cut = 0; cut < len - FRAME_HEAD; cut++)
            CHECK_INT(msg_decode(frame + FRAME_HEAD, cut, &out), -1);
        frame[len] = 0; /* trailing bytes are no better */
        CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD + 1, &out),
                  -1);
    }
}

static void absurd_lengths_are_refused(void)
{
    static const uint8_t empty[] = {0, 0, 0}, big[] = {1, 1, 0},
                         huge[] = {0xFF, 0xFF}, http[] = "GET / HTTP/1.1";
    static const uint8_t max[] = {1, 0, 0};
    CHECK_INT(msg_frame(empty, 3), -1);
    CHECK_INT(msg_frame(big, 3), -1);
    CHECK_INT(msg_frame(huge, 2), -1);
    CHECK_INT(msg_frame(huge, 1), -1); /* no need to wait for more */
    CHECK_INT(msg_frame(http, 14), -1);
    CHECK_INT(msg_frame(max, 3), 0);
}

static int is_clean(const char *s, size_t cap)
{
    char again[LAN_CHAT_CAP];
    if (!memchr(s, '\0', cap))
        return 0;
    text_clean(again, sizeof again, s);
    return strcmp(again, s) == 0;
}

/* Whatever decodes must be safe to use without another look. */
static void check_safe(const Msg *m)
{
    int i;
    CHECK(m->seat >= -1 && m->seat < LUDO_SEATS);
    CHECK(m->seat >= 0 || m->type == MSG_HELLO);
    CHECK(m->token >= 0 && m->token < LUDO_TOKENS);
    CHECK(m->die >= 0 && m->die <= 6);
    CHECK(m->type != MSG_ROLL || m->die >= 1);
    CHECK(is_clean(m->text, sizeof m->text));
    if (m->type == MSG_HELLO && m->version == LAN_PROTOCOL)
        CHECK(m->text[0] && strlen(m->text) < NAME_CAP);
    if (m->type == MSG_LOBBY || m->type == MSG_WELCOME) {
        LudoRules clamped = m->lobby.rules;
        ludo_rules_clamp(&clamped);
        CHECK(memcmp(&clamped, &m->lobby.rules, sizeof clamped) == 0);
        CHECK(m->lobby.room[0] && is_clean(m->lobby.room, LAN_ROOM_CAP));
        for (i = 0; i < LUDO_SEATS; i++) {
            const Seat *s = &m->lobby.seat[i];
            CHECK(s->kind < SEAT_KINDS && s->level < 3);
            CHECK(s->online <= 1 && s->ready <= 1);
            CHECK(is_clean(s->name, NAME_CAP));
            CHECK(s->name[0] || s->kind == SEAT_OPEN ||
                  s->kind == SEAT_CLOSED);
        }
    }
    if (m->type == MSG_START || m->type == MSG_SYNC)
        CHECK(ludo_valid(&m->game));
}

static void mutated_messages_stay_harmless(void)
{
    int round, accepted = 0;
    Msg valid[TYPES];
    for (round = 0; round < TYPES; round++)
        fill_msg(&valid[round], all_types[round]);
    for (round = 0; round < 60000; round++) {
        uint8_t frame[FRAME_MAX];
        Msg out;
        int len = msg_encode(&valid[noise() % (unsigned)TYPES], frame);
        int body = len - FRAME_HEAD, hits = 1 + (int)(noise() % 3);
        while (hits-- > 0)
            frame[FRAME_HEAD + noise() % (unsigned)body] = (uint8_t)noise();
        if (noise() % 4 == 0)
            body = (int)(noise() % (unsigned)(body + 1));
        if (msg_decode(frame + FRAME_HEAD, body, &out) == 0) {
            check_safe(&out);
            accepted++;
        }
    }
    CHECK(accepted > 1000); /* the fuzzer does reach the checks above */
}

static void random_bytes_stay_harmless(void)
{
    int round, i;
    for (round = 0; round < 60000; round++) {
        uint8_t body[BODY_MAX];
        uint32_t nonce;
        Msg out;
        Answer a;
        int len = (int)(noise() % (BODY_MAX + 1));
        for (i = 0; i < len; i++)
            body[i] = (uint8_t)noise();
        if (len)
            body[0] = all_types[noise() % (unsigned)TYPES];
        if (msg_decode(body, len, &out) == 0)
            check_safe(&out);
        CHECK_INT(probe_decode(body, len, &nonce), -1);
        CHECK_INT(answer_decode(body, len, &a), -1);
    }
}

static void other_versions_still_introduce_themselves(void)
{
    uint8_t frame[FRAME_MAX];
    Msg in, out;
    int len;
    fill_msg(&in, MSG_HELLO);
    in.version = LAN_PROTOCOL + 1;
    len = msg_encode(&in, frame);
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), 0);
    CHECK_INT(out.version, LAN_PROTOCOL + 1);
    /* even if the rest of that HELLO looks nothing like ours */
    CHECK_INT(msg_decode(frame + FRAME_HEAD, 6, &out), 0);
    CHECK_INT(out.version, LAN_PROTOCOL + 1);
    frame[FRAME_HEAD + 1] ^= 1; /* magic */
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), -1);
}

static void names_are_cleaned_and_never_empty(void)
{
    uint8_t frame[FRAME_MAX];
    Msg in, out;
    int len;
    fill_msg(&in, MSG_HELLO);
    strcpy(in.text, "\x1b\x07  ");
    len = msg_encode(&in, frame);
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), 0);
    CHECK_STR(out.text, "Player");
    strcpy(in.text, "\x1b[2Jan extremely long name");
    len = msg_encode(&in, frame);
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), 0);
    CHECK_STR(out.text, "[2Jan extremely");
}

static void impossible_games_are_refused(void)
{
    uint8_t frame[FRAME_MAX];
    Msg in, out;
    int len;
    fill_msg(&in, MSG_SYNC);
    in.game.turn = 4;
    len = msg_encode(&in, frame);
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), -1);
    fill_msg(&in, MSG_SYNC);
    in.game.pos[1][2] = 57;
    len = msg_encode(&in, frame);
    CHECK_INT(msg_decode(frame + FRAME_HEAD, len - FRAME_HEAD, &out), -1);
}

static void probes_and_answers_round_trip(void)
{
    uint8_t buf[PROBE_SIZE];
    uint32_t nonce = 0;
    Answer in, out;
    int len, cut;

    CHECK_INT(probe_encode(0xCAFEF00Du, buf), PROBE_SIZE);
    CHECK_INT(probe_decode(buf, PROBE_SIZE, &nonce), 0);
    CHECK_INT(nonce, 0xCAFEF00Du);
    CHECK_INT(probe_decode(buf, PROBE_SIZE - 1, &nonce), -1);
    CHECK_INT(answer_decode(buf, PROBE_SIZE, &out), -1);

    memset(&in, 0, sizeof in);
    in.nonce = 7;
    in.id = 0x11223344u;
    in.playing = 1;
    in.players = 3;
    in.seats = 4;
    strcpy(in.room, "a room of 24 characters!");
    strcpy(in.host, "sixteen bytes ok");
    len = answer_encode(&in, buf);
    CHECK(len <= PROBE_SIZE); /* never more than what was asked with */
    CHECK_INT(answer_decode(buf, len, &out), 0);
    CHECK_INT(out.nonce, 7);
    CHECK_INT(out.id, 0x11223344u);
    CHECK_INT(out.version, LAN_PROTOCOL);
    CHECK_INT(out.playing, 1);
    CHECK_INT(out.players, 3);
    CHECK_INT(out.seats, 4);
    CHECK_STR(out.room, in.room);
    CHECK_STR(out.host, in.host);
    for (cut = 0; cut < len; cut++)
        CHECK_INT(answer_decode(buf, cut, &out), -1);
}

static void queue_keeps_order(void)
{
    static EventQueue q;
    LanEvent ev;
    int in = 0, out = 0, round;
    for (round = 0; round < 500; round++) {
        int n = (int)(noise() % 40);
        while (n-- > 0 && queue_room(&q) > 0)
            queue_push(&q, LAN_ROLL, 0)->die = in++;
        n = (int)(noise() % 40);
        while (n-- > 0 && queue_pop(&q, &ev))
            CHECK_INT(ev.die, out++);
    }
    while (queue_pop(&q, &ev))
        CHECK_INT(ev.die, out++);
    CHECK_INT(in, out);
    CHECK_INT(queue_room(&q), QUEUE_MAX);
}

int main(void)
{
    RUN(every_message_round_trips);
    RUN(largest_messages_fit);
    RUN(layout_is_fixed);
    RUN(truncated_messages_are_refused);
    RUN(absurd_lengths_are_refused);
    RUN(mutated_messages_stay_harmless);
    RUN(random_bytes_stay_harmless);
    RUN(other_versions_still_introduce_themselves);
    RUN(names_are_cleaned_and_never_empty);
    RUN(impossible_games_are_refused);
    RUN(probes_and_answers_round_trip);
    RUN(queue_keeps_order);
    return CHECK_REPORT("proto");
}
