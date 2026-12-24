/* lan.h - play over the local network.
 *
 * The host owns the game: it rolls the dice, checks every request and
 * broadcasts the outcome. Clients replay the outcome on their own copy of the
 * engine and compare hashes. All calls are non-blocking; call the matching
 * *_poll() often (every frame) and then drain *_event().
 *
 * Nothing here draws or reads the keyboard. All text handed to the caller has
 * already been through text_clean().
 */
#ifndef CLUDO_LAN_H
#define CLUDO_LAN_H

#include <stdint.h>

#include "engine.h"
#include "seat.h"

#define LAN_PROTOCOL   1
#define LAN_PORT       47650 /* TCP and UDP; the next LAN_PORT_TRIES - 1 are
                                tried when it is taken */
#define LAN_PORT_TRIES 4
#define LAN_ROOM_CAP   25
#define LAN_CHAT_CAP   121
#define LAN_TICKET     16    /* bytes that let a dropped player come back */

typedef struct {
    char room[LAN_ROOM_CAP];
    Seat seat[LUDO_SEATS];
    LudoRules rules;
    uint8_t turn_secs; /* 0 = no limit */
    uint8_t playing;
} Lobby;

typedef enum {
    LAN_NONE,
    /* host */
    LAN_JOINED,    /* seat filled by a new player                          */
    LAN_LEFT,      /* seat lost its connection (lobby: seat is open again;
                      playing: seat kept, online = 0)                      */
    LAN_RETURNED,  /* seat reconnected during a game                       */
    LAN_READY,     /* seat toggled ready                                   */
    LAN_WANT_ROLL, /* seat asks to roll                                    */
    LAN_WANT_MOVE, /* seat asks to move `token`                            */
    LAN_WANT_SYNC, /* seat asks for the full state: answer lan_host_sync   */
    /* client */
    LAN_WELCOME,   /* accepted; `seat` is ours                             */
    LAN_LOBBY,     /* lobby changed                                        */
    LAN_START,     /* `game` begins (or we rejoined it)                    */
    LAN_ROLL,      /* `seat` rolled `die`; state must hash to `hash`       */
    LAN_MOVE,      /* `seat` moved `token`; state must hash to `hash`      */
    LAN_SYNC,      /* replace the local state with `game`                  */
    LAN_ENDED,     /* host went back to the lobby                          */
    LAN_CLOSED,    /* connection over; `text` says why                     */
    /* both */
    LAN_CHAT       /* `seat` said `text`                                   */
} LanEventType;

typedef struct {
    LanEventType type;
    int seat, die, token;
    int final; /* LAN_CLOSED: the host meant it, so trying again is useless */
    uint32_t hash;
    LudoGame game;
    char text[LAN_CHAT_CAP];
} LanEvent;

/* Call once before anything else here. 0 ok, -1 failure. */
int lan_init(void);
void lan_shutdown(void);

/* ---- host ------------------------------------------------------------- */
typedef struct LanHost LanHost;

/* Seats marked SEAT_OPEN can be taken by joining players.
 * discoverable: answer LAN scans. err receives a readable reason on failure. */
LanHost *lan_host_open(const Lobby *lobby, uint16_t port, int discoverable,
                       char *err, int errcap);
void lan_host_close(LanHost *h); /* tells clients, then frees */
void lan_host_poll(LanHost *h);
int lan_host_event(LanHost *h, LanEvent *ev); /* 1 = filled, 0 = empty */
uint16_t lan_host_port(const LanHost *h);

/* The live lobby. Change it freely, then publish to send it to everyone.
 * Closing or replacing a SEAT_REMOTE seat disconnects that player. */
Lobby *lan_host_lobby(LanHost *h);
void lan_host_publish(LanHost *h);
void lan_host_kick(LanHost *h, int seat, const char *reason);

void lan_host_start(LanHost *h, const LudoGame *g); /* sets lobby.playing  */
void lan_host_end(LanHost *h);                      /* back to the lobby   */
void lan_host_roll(LanHost *h, int seat, int die, uint32_t hash);
void lan_host_move(LanHost *h, int seat, int token, uint32_t hash);
/* Send the full state to one seat, or to all with seat = -1. The most recent
 * state is needed when a player rejoins, so answer LAN_RETURNED with this. */
void lan_host_sync(LanHost *h, int seat, const LudoGame *g);
void lan_host_chat(LanHost *h, int seat, const char *text);

/* ---- client ----------------------------------------------------------- */
typedef struct LanClient LanClient;

typedef enum {
    LAN_CONNECTING, LAN_IN_LOBBY, LAN_IN_GAME, LAN_OFFLINE
} LanState;

/* Starts connecting and returns at once. address is an IP or host name with
 * an optional ":port". want_seat: preferred colour or -1. ticket: from an
 * earlier lan_client_ticket() to reclaim a seat, or NULL. */
LanClient *lan_client_open(const char *address, const char *name,
                           int want_seat, const uint8_t *ticket,
                           char *err, int errcap);
void lan_client_close(LanClient *c); /* says goodbye, then frees */
void lan_client_poll(LanClient *c);
int lan_client_event(LanClient *c, LanEvent *ev);
LanState lan_client_state(const LanClient *c);
int lan_client_seat(const LanClient *c); /* -1 until welcomed */
const uint8_t *lan_client_ticket(const LanClient *c);
const Lobby *lan_client_lobby(const LanClient *c);
int lan_client_ping_ms(const LanClient *c); /* -1 unknown */
/* The host as "a.b.c.d:port". Reconnecting with it never has to look up a
 * name, which could block. */
const char *lan_client_address(const LanClient *c);

void lan_client_ready(LanClient *c, int ready);
void lan_client_roll(LanClient *c);
void lan_client_move(LanClient *c, int token);
void lan_client_want_sync(LanClient *c);
void lan_client_chat(LanClient *c, const char *text);

/* ---- finding games ---------------------------------------------------- */
typedef struct {
    char room[LAN_ROOM_CAP];
    char host[NAME_CAP];
    char address[64]; /* "192.168.1.20:47650", ready for lan_client_open */
    uint32_t id; /* stays the same while the room is open */
    uint8_t players, seats, playing, compatible;
    uint64_t seen_ms;
} LanRoom;

typedef struct LanScan LanScan;

LanScan *lan_scan_open(void);
void lan_scan_close(LanScan *s);
void lan_scan_poll(LanScan *s); /* re-broadcasts about once a second */
/* Rooms heard from in the last few seconds, in a stable order. */
int lan_scan_list(LanScan *s, LanRoom *out, int max);

/* This machine's IPv4 addresses, most likely LAN address first. */
int lan_local_addresses(char out[][16], int max);

#endif
