/* proto.h - everything both ends of a LAN connection share: the messages, how
 * they look on the wire, the buffered link that carries them and the queue of
 * events for the application.
 *
 * On the wire a message is a frame: a 16-bit length, then that many bytes, the
 * first of which is the MsgType. Integers are big-endian; text is one length
 * byte followed by UTF-8. Decoding trusts nothing: every value that comes out
 * is in range and every text has been through text_clean().
 */
#ifndef CLUDO_PROTO_H
#define CLUDO_PROTO_H

#include <stdint.h>

#include "lan.h"
#include "net.h"

#define FRAME_HEAD 2
#define BODY_MAX   256
#define FRAME_MAX  (FRAME_HEAD + BODY_MAX)

/* The start of HELLO (type, magic, version) and all of REFUSE must keep their
 * layout forever, so that different versions can still tell each other why
 * they cannot play together. */
typedef enum {
    /* client to host; requests never name a seat: it is the connection's */
    MSG_HELLO = 1,  /* magic, version, want_seat, ticket (16), text = name */
    MSG_ASK_READY,  /* on                                                  */
    MSG_ASK_ROLL,
    MSG_ASK_MOVE,   /* token                                               */
    MSG_ASK_SYNC,
    MSG_SAY,        /* text                                                */
    /* host to client */
    MSG_WELCOME = 16, /* seat, ticket (16), lobby                          */
    MSG_REFUSE,       /* text = reason; the connection ends                */
    MSG_LOBBY,        /* lobby                                             */
    MSG_START,        /* game                                              */
    MSG_ROLL,         /* seat, die, hash                                   */
    MSG_MOVE,         /* seat, token, hash                                 */
    MSG_SYNC,         /* game                                              */
    MSG_END,
    MSG_CHAT,         /* seat, text                                        */
    /* both ways */
    MSG_PING = 32,  /* stamp                                               */
    MSG_PONG,       /* stamp of the ping                                   */
    MSG_BYE         /* text = reason, may be empty; the connection ends    */
} MsgType;

/* One decoded message. Only the fields of its type are meaningful. */
typedef struct {
    uint8_t type;
    uint8_t version; /* HELLO; when it differs, nothing else is filled in  */
    uint8_t on;
    int seat;        /* 0..3; for HELLO the wanted seat or -1              */
    int die, token;
    uint32_t hash, stamp;
    uint8_t ticket[LAN_TICKET]; /* all zero = none                         */
    char text[LAN_CHAT_CAP];
    Lobby lobby;
    LudoGame game;
} Msg;

/* Writes a complete frame and returns its length. */
int msg_encode(const Msg *m, uint8_t out[FRAME_MAX]);
/* Length of the frame at the start of buf, 0 if more bytes are needed, -1 if
 * no valid frame can start like this. */
int msg_frame(const uint8_t *buf, int len);
/* body: the frame without its length. 0 ok, -1 malformed. */
int msg_decode(const uint8_t *body, int len, Msg *out);

int ticket_is_empty(const uint8_t ticket[LAN_TICKET]);

/* ---- finding games ----------------------------------------------------- */

/* A probe is padded to the size of the largest answer, so that hosts can never
 * be abused to amplify traffic. This layout is also fixed forever. */
#define PROBE_SIZE 64

typedef struct {
    uint32_t nonce; /* copied from the probe                              */
    uint32_t id;    /* random per host: one host may answer several times */
    uint8_t version, playing, players, seats;
    char room[LAN_ROOM_CAP];
    char host[NAME_CAP];
} Answer;

int probe_encode(uint32_t nonce, uint8_t out[PROBE_SIZE]);
int probe_decode(const uint8_t *buf, int len, uint32_t *nonce);
int answer_encode(const Answer *a, uint8_t out[PROBE_SIZE]);
int answer_decode(const uint8_t *buf, int len, Answer *out);

/* lan_scan_open() on other ports, for tests. */
LanScan *lan_scan_open_at(uint16_t first_port);

/* ---- link: a socket with buffers and heartbeats ------------------------- */

#define LINK_PING_MS    2000
#define LINK_SILENCE_MS 8000

typedef struct {
    NetSock sock;
    uint8_t rx[4 * FRAME_MAX], tx[32 * FRAME_MAX];
    int rx_len, tx_len;
    uint8_t ended;   /* the other side closed, or the connection broke     */
    uint8_t choked;  /* the other side stopped reading                     */
    uint8_t waiting; /* for a pong                                         */
    uint32_t stamp;  /* of the latest ping                                 */
    uint64_t pinged_ms, heard_ms, beat_ms;
    int ping_ms;     /* -1 unknown                                         */
} Link;

void link_open(Link *l, NetSock s);
void link_close(Link *l);
/* 1 = *m is filled, 0 = nothing complete yet, -1 = the peer sent garbage.
 * Pings are answered before they are returned; callers ignore them. */
int link_next(Link *l, Msg *m);
void link_send(Link *l, const Msg *m);
void link_flush(Link *l);
/* Keep the connection alive; call once per poll, after reading.
 * Returns -1 once the peer has been silent for too long. */
int link_beat(Link *l);
/* The peer cannot be blamed for silence while we do not read. */
void link_excuse(Link *l);
/* Say no more: flush and close our half. Then call link_drained() until it
 * returns 1 (peer closed too) before link_close(), because closing with unread
 * input would destroy our last words on their way. */
void link_finish(Link *l);
int link_drained(Link *l);

/* ---- events for the application ---------------------------------------- */

#define QUEUE_MAX 128

typedef struct {
    LanEvent item[QUEUE_MAX];
    int head, count;
} EventQueue;

int queue_room(const EventQueue *q);
/* A cleared event of the given type to fill in. Callers make sure there is
 * room first: they stop reading their sockets when it gets tight. */
LanEvent *queue_push(EventQueue *q, LanEventType type, int seat);
int queue_pop(EventQueue *q, LanEvent *out);

#endif
