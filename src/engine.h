/* engine.h - the complete rules of Ludo, with no I/O and no randomness.
 *
 * The engine is a deterministic state machine. Callers feed it die values and
 * token choices; it updates the state and describes what happened in a
 * LudoEvent. Network peers replay the same inputs and reach the same state.
 *
 * Seats and colours are the same thing, numbered clockwise:
 *     0 RED (top-left)   1 GREEN (top-right)
 *     3 BLUE (bottom-left)   2 YELLOW (bottom-right)
 *
 * A token's position is relative to its own colour:
 *     -1        in the yard
 *     0         on its own start square
 *     1..50     on the shared 52-square track
 *     51..55    in its private home column
 *     56        home (finished)
 */
#ifndef CLUDO_ENGINE_H
#define CLUDO_ENGINE_H

#include <stdint.h>

#define LUDO_SEATS      4
#define LUDO_TOKENS     4
#define LUDO_TRACK      52
#define LUDO_YARD       (-1)
#define LUDO_TRACK_LAST 50
#define LUDO_COLUMN     51
#define LUDO_HOME       56

enum { LUDO_RED, LUDO_GREEN, LUDO_YELLOW, LUDO_BLUE };

typedef enum {
    LUDO_PH_ROLL, /* waiting for the player on turn to roll       */
    LUDO_PH_MOVE, /* die is known, waiting for a token choice     */
    LUDO_PH_OVER  /* final ranking is known                       */
} LudoPhase;

/* House rules. Every field is 0/1 unless noted. */
typedef struct {
    uint8_t release_on_one;   /* a 1 also brings a token out (6 always does)  */
    uint8_t safe_stars;       /* the 4 star squares are safe                  */
    uint8_t blocks;           /* 2+ tokens of one colour block opponents      */
    uint8_t bonus_capture;    /* capturing grants another roll                */
    uint8_t bonus_home;       /* bringing a token home grants another roll    */
    uint8_t three_sixes;      /* a third 6 in a row is void and ends the turn */
    uint8_t capture_to_enter; /* a colour must capture once before it may use
                                 its home column; until then it laps again    */
    uint8_t teams;            /* RED+YELLOW against GREEN+BLUE (needs 4)      */
    uint8_t tokens_to_win;    /* 1..4 tokens home to finish                   */
    uint8_t start_out;        /* 0..4 tokens already on the start square      */
} LudoRules;

typedef struct {
    uint32_t rolls, sixes, captures, losses, steps;
} LudoSeatStats;

typedef struct {
    LudoRules rules;
    uint8_t seated[LUDO_SEATS];             /* seat takes part              */
    int8_t pos[LUDO_SEATS][LUDO_TOKENS];
    uint8_t has_captured[LUDO_SEATS];
    uint8_t rank[LUDO_SEATS];               /* 0 = playing, else 1..4       */
    uint8_t ranked;                         /* how many ranks are assigned  */
    uint8_t turn;                           /* seat on turn                 */
    uint8_t phase;                          /* LudoPhase                    */
    uint8_t die;                            /* 0 when not rolled            */
    uint8_t sixes;                          /* consecutive 6s this turn     */
    uint32_t turn_no;                       /* starts at 1                  */
    LudoSeatStats stats[LUDO_SEATS];
} LudoGame;

enum {
    LUDO_EV_ROLL     = 1 << 0,  /* a die was rolled                         */
    LUDO_EV_MOVE     = 1 << 1,  /* a token moved                            */
    LUDO_EV_RELEASE  = 1 << 2,  /* ...out of the yard                       */
    LUDO_EV_CAPTURE  = 1 << 3,  /* ...and captured (see cap_* fields)       */
    LUDO_EV_HOME     = 1 << 4,  /* ...and reached home                      */
    LUDO_EV_NO_MOVE  = 1 << 5,  /* the roll had no legal move               */
    LUDO_EV_VOID     = 1 << 6,  /* third 6 in a row, roll voided            */
    LUDO_EV_AGAIN    = 1 << 7,  /* the same seat rolls again                */
    LUDO_EV_NEXT     = 1 << 8,  /* the turn passed to game->turn            */
    LUDO_EV_FINISHED = 1 << 9,  /* the moving seat got its final rank       */
    LUDO_EV_OVER     = 1 << 10  /* the game ended                           */
};

typedef struct {
    uint32_t flags;
    uint8_t seat;       /* who rolled / decided                             */
    uint8_t color;      /* whose token moved (partner's in team endgame)    */
    uint8_t token;
    int8_t from, to;
    uint8_t die;
    uint8_t cap_count;  /* captured tokens                                  */
    uint8_t cap_color[LUDO_TOKENS * 3];
    uint8_t cap_token[LUDO_TOKENS * 3];
    int8_t cap_from[LUDO_TOKENS * 3];
} LudoEvent;

/* Rule presets. */
void ludo_rules_classic(LudoRules *r); /* stars, blocks, all bonuses, 3 sixes */
void ludo_rules_quick(LudoRules *r);   /* classic, 1 token out, 2 to win,
                                          a 1 also releases                  */
void ludo_rules_master(LudoRules *r);  /* classic + capture_to_enter         */
void ludo_rules_clamp(LudoRules *r);   /* force every field into range       */

/* seat_mask bit n seats colour n; at least two bits must be set. The first
 * seated colour from `first` clockwise starts. teams is cleared unless all
 * four are seated. Returns 0, or -1 for an invalid mask. */
int ludo_init(LudoGame *g, const LudoRules *rules, unsigned seat_mask,
              int first);

/* Apply a die value (1..6) in LUDO_PH_ROLL. When there is no legal move, or
 * the roll is void, the turn advances at once. Returns 0, or -1 if illegal. */
int ludo_roll(LudoGame *g, int die, LudoEvent *ev);

/* Move a token in LUDO_PH_MOVE. Returns 0, or -1 if illegal (no change). */
int ludo_move(LudoGame *g, int token, LudoEvent *ev);

/* Bit n set = token n may move. 0 outside LUDO_PH_MOVE. */
unsigned ludo_legal(const LudoGame *g);

/* Where the token of `color` would end up, or LUDO_YARD - 1 if illegal.
 * Works in any phase; `die` is a parameter so bots can look ahead. */
int ludo_target(const LudoGame *g, int color, int token, int die);

/* The colour whose tokens the seat on turn moves: itself, or its partner once
 * the seat has finished in a team game. */
int ludo_mover(const LudoGame *g);

/* The square after pos when `color` walks one step (used for animation and
 * path checks). Handles leaving the yard, entering the column and re-lapping. */
int ludo_next_pos(const LudoGame *g, int color, int pos);

/* Shared-track index 0..51 (0 = RED start, clockwise), or -1 when the token is
 * not on the shared track. GREEN starts at 13, YELLOW at 26, BLUE at 39. */
int ludo_track_index(int color, int pos);

int ludo_is_star(int track);                      /* 8, 21, 34, 47          */
int ludo_is_start(int track);                     /* 0, 13, 26, 39          */
int ludo_is_safe(const LudoGame *g, int track);   /* starts, stars if on    */
int ludo_partner(int color);                      /* opposite colour        */
int ludo_same_side(const LudoGame *g, int a, int b);
int ludo_home_count(const LudoGame *g, int color);
int ludo_progress(const LudoGame *g, int color);  /* 0..100 percent         */

/* Hash of all rule-relevant state, equal on every platform. */
uint32_t ludo_hash(const LudoGame *g);

/* Nonzero if g is a state the engine could be in: use on anything read from
 * disk or the network before trusting it. */
int ludo_valid(const LudoGame *g);

extern const char *const ludo_color_name[LUDO_SEATS]; /* "Red", ...         */

#endif
