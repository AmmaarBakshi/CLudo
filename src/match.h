/* match.h - one running game, wherever its players sit.
 *
 * A Match hides whether a game is local, hosted for the network or joined over
 * the network. It decides when bots act, enforces turn limits, forwards
 * requests and turns everything that happens into an ordered event stream that
 * the user interface plays back as animation.
 */
#ifndef CLUDO_MATCH_H
#define CLUDO_MATCH_H

#include <stdint.h>

#include "engine.h"
#include "lan.h"
#include "seat.h"
#include "store.h"

typedef enum {
    MATCH_NONE,
    MATCH_ROLL, /* `ev` describes the roll                                  */
    MATCH_MOVE, /* `ev` describes the move                                  */
    MATCH_SYNC  /* the state was replaced: show `after` without animation   */
} MatchEventType;

typedef struct {
    MatchEventType type;
    LudoEvent ev;
    LudoGame after; /* state once this event has been shown */
} MatchEvent;

typedef enum {
    NOTICE_CHAT, /* seat said text                        */
    NOTICE_INFO  /* something happened to seat's player   */
} NoticeType;

typedef struct {
    NoticeType type;
    int seat;
    char text[LAN_CHAT_CAP + NAME_CAP];
} Notice;

typedef enum {
    LINK_NONE,  /* no network involved                             */
    LINK_OK,
    LINK_RETRY, /* client lost the host and is trying to return     */
    LINK_ENDED, /* the host went back to the lobby                  */
    LINK_DEAD   /* gave up; match_link_text() says why              */
} MatchLink;

typedef struct Match Match;

/* first < 0 picks a random starting colour. seed 0 means unpredictable dice. */
Match *match_new_local(const Seat seat[LUDO_SEATS], const LudoRules *rules,
                       int first, uint64_t seed);
Match *match_new_resume(const SaveGame *save, uint64_t seed);
/* Starts the game set up in the host's lobby; open seats are closed. The host
 * stays owned by the caller. NULL if fewer than two seats are filled. */
Match *match_new_host(LanHost *host);
/* The client is owned by the match, which may replace it when reconnecting.
 * Take it back with match_release_client(). */
Match *match_new_client(LanClient *client, const LudoGame *game,
                        const char *name);
LanClient *match_release_client(Match *m);
void match_free(Match *m);

/* Bots wait this long before each action, counted from when the UI is idle. */
void match_set_pace(Match *m, unsigned ms);

/* Call every frame. ui_idle: all events were consumed and no animation runs. */
void match_update(Match *m, uint64_t now, int ui_idle);
int match_event(Match *m, MatchEvent *out);   /* 1 = filled, 0 = none */
int match_notice(Match *m, Notice *out);      /* 1 = filled, 0 = none */

const LudoGame *match_game(const Match *m);   /* newest state, may be ahead
                                                 of what is on screen      */
const Seat *match_seat(const Match *m, int seat);
int match_is_mine(const Match *m, int seat);  /* played at this device     */
int match_is_lan(const Match *m);
int match_is_host(const Match *m);

/* The seat that may act on this device right now, or -1. */
int match_actor(const Match *m);
int match_roll(Match *m, uint64_t now);       /* 0 ok, -1 not allowed now  */
int match_move(Match *m, int token, uint64_t now);

/* LAN only. A host without a seat of its own has no name to speak under. */
int match_can_chat(const Match *m);
void match_chat(Match *m, const char *text);
int match_seconds_left(const Match *m, uint64_t now); /* -1 = no limit     */
MatchLink match_link(const Match *m);
const char *match_link_text(const Match *m);
/* After LINK_ENDED: the host has already moved on, by starting another game
 * or by leaving, so the lobby has news for this guest. */
int match_lobby_calls(const Match *m);

/* 0, or -1 for LAN games and finished ones, which cannot be saved. */
int match_save(const Match *m, SaveGame *out);

#endif
