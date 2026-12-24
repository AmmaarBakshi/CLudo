/* engine.c - the rules of Ludo. See engine.h for the model. */
#include "engine.h"

#include <string.h>

#define ILLEGAL       (LUDO_YARD - 1)
#define SIDE_LENGTH   (LUDO_TRACK / LUDO_SEATS) /* squares between two starts */
#define STAR_OFFSET   8                         /* squares from start to star */

const char *const ludo_color_name[LUDO_SEATS] = {
    "Red", "Green", "Yellow", "Blue"
};

/* ---- rules ------------------------------------------------------------ */

void ludo_rules_classic(LudoRules *r)
{
    memset(r, 0, sizeof *r);
    r->safe_stars = 1;
    r->blocks = 1;
    r->bonus_capture = 1;
    r->bonus_home = 1;
    r->three_sixes = 1;
    r->tokens_to_win = LUDO_TOKENS;
}

void ludo_rules_quick(LudoRules *r)
{
    ludo_rules_classic(r);
    r->release_on_one = 1;
    r->start_out = 1;
    r->tokens_to_win = 2;
}

void ludo_rules_master(LudoRules *r)
{
    ludo_rules_classic(r);
    r->capture_to_enter = 1;
}

void ludo_rules_clamp(LudoRules *r)
{
    r->release_on_one = r->release_on_one != 0;
    r->safe_stars = r->safe_stars != 0;
    r->blocks = r->blocks != 0;
    r->bonus_capture = r->bonus_capture != 0;
    r->bonus_home = r->bonus_home != 0;
    r->three_sixes = r->three_sixes != 0;
    r->capture_to_enter = r->capture_to_enter != 0;
    r->teams = r->teams != 0;
    if (r->tokens_to_win < 1)
        r->tokens_to_win = 1;
    if (r->tokens_to_win > LUDO_TOKENS)
        r->tokens_to_win = LUDO_TOKENS;
    if (r->start_out > LUDO_TOKENS)
        r->start_out = LUDO_TOKENS;
}

/* ---- board ------------------------------------------------------------ */

int ludo_track_index(int color, int pos)
{
    if (color < 0 || color >= LUDO_SEATS || pos < 0 || pos > LUDO_TRACK_LAST)
        return -1;
    return (color * SIDE_LENGTH + pos) % LUDO_TRACK;
}

int ludo_is_star(int track)
{
    return track >= 0 && track < LUDO_TRACK &&
           track % SIDE_LENGTH == STAR_OFFSET;
}

int ludo_is_start(int track)
{
    return track >= 0 && track < LUDO_TRACK && track % SIDE_LENGTH == 0;
}

int ludo_is_safe(const LudoGame *g, int track)
{
    return ludo_is_start(track) || (g->rules.safe_stars && ludo_is_star(track));
}

int ludo_partner(int color)
{
    return (color + LUDO_SEATS / 2) % LUDO_SEATS;
}

int ludo_same_side(const LudoGame *g, int a, int b)
{
    return a == b || (g->rules.teams && ludo_partner(a) == b);
}

/* Is the home column still closed to the colour, for want of a capture? */
static int is_lapping(const LudoGame *g, int color)
{
    return g->rules.capture_to_enter && !g->has_captured[color];
}

int ludo_next_pos(const LudoGame *g, int color, int pos)
{
    if (pos == LUDO_TRACK_LAST && is_lapping(g, color))
        return 0;
    return pos < LUDO_HOME ? pos + 1 : LUDO_HOME;
}

/* ---- standings -------------------------------------------------------- */

int ludo_home_count(const LudoGame *g, int color)
{
    int t, n = 0;
    for (t = 0; t < LUDO_TOKENS; t++)
        n += g->pos[color][t] == LUDO_HOME;
    return n;
}

/* Has the colour brought home as many tokens as it needs? Its other tokens
 * then stay where they are: they never move again, but can be captured. */
static int is_done(const LudoGame *g, int color)
{
    return ludo_home_count(g, color) >= g->rules.tokens_to_win;
}

/* Squares covered by the leading tokens, counting only as many tokens as are
 * needed to finish. Yard = 0, home = 57. */
static int covered(const LudoGame *g, int color)
{
    int used[LUDO_TOKENS] = {0};
    int n, t, sum = 0;
    for (n = 0; n < g->rules.tokens_to_win; n++) {
        int best = -1;
        for (t = 0; t < LUDO_TOKENS; t++)
            if (!used[t] &&
                (best < 0 || g->pos[color][t] > g->pos[color][best]))
                best = t;
        used[best] = 1;
        sum += g->pos[color][best] - LUDO_YARD;
    }
    return sum;
}

int ludo_progress(const LudoGame *g, int color)
{
    int full = g->rules.tokens_to_win * (LUDO_HOME - LUDO_YARD);
    return covered(g, color) * 100 / full;
}

/* ---- where tokens may go ---------------------------------------------- */

/* A block is fair because its owner runs out of other moves and has to open
 * it. That is not so for a colour that is done (its tokens never move again)
 * or lapping (its other tokens can circle for ever), and such a wall could
 * stop the game for good. So those colours have no blocks. */
static int can_block(const LudoGame *g, int color)
{
    return g->rules.blocks && !is_done(g, color) && !is_lapping(g, color);
}

/* The squares closed to `color`, one bit per square of the shared track: those
 * holding two tokens of one opposing colour. */
static uint64_t closed_squares(const LudoGame *g, int color)
{
    uint64_t closed = 0;
    int c, t;
    for (c = 0; c < LUDO_SEATS; c++) {
        uint64_t seen = 0;
        if (ludo_same_side(g, c, color) || !can_block(g, c))
            continue;
        for (t = 0; t < LUDO_TOKENS; t++) {
            int track = ludo_track_index(c, g->pos[c][t]);
            uint64_t bit = track < 0 ? 0 : UINT64_C(1) << track;
            closed |= seen & bit;
            seen |= bit;
        }
    }
    return closed;
}

/* ludo_target() for checked arguments, with closed_squares() at hand. */
static int walk(const LudoGame *g, int color, int token, int die,
                uint64_t closed)
{
    int pos = g->pos[color][token], step;
    /* Coming out is always allowed, even next to an opposing block: a colour
     * must not be locked into its yard. */
    if (pos == LUDO_YARD)
        return die == 6 || (die == 1 && g->rules.release_on_one) ? 0 : ILLEGAL;
    for (step = 0; step < die; step++) {
        int track;
        if (pos == LUDO_HOME)
            return ILLEGAL; /* overshoots: home needs the exact count */
        pos = ludo_next_pos(g, color, pos);
        track = ludo_track_index(color, pos);
        if (track >= 0 && (closed >> track & 1u))
            return ILLEGAL;
    }
    return pos;
}

static int can_move(const LudoGame *g, int color)
{
    return g->seated[color] && !is_done(g, color);
}

int ludo_target(const LudoGame *g, int color, int token, int die)
{
    if (color < 0 || color >= LUDO_SEATS || token < 0 ||
        token >= LUDO_TOKENS || die < 1 || die > 6 || !can_move(g, color))
        return ILLEGAL;
    return walk(g, color, token, die, closed_squares(g, color));
}

int ludo_mover(const LudoGame *g)
{
    if (g->rules.teams && is_done(g, g->turn))
        return ludo_partner(g->turn);
    return g->turn;
}

unsigned ludo_legal(const LudoGame *g)
{
    uint64_t closed;
    unsigned mask = 0;
    int t, color;
    if (g->phase != LUDO_PH_MOVE)
        return 0;
    color = ludo_mover(g);
    if (!can_move(g, color))
        return 0;
    closed = closed_squares(g, color);
    for (t = 0; t < LUDO_TOKENS; t++)
        if (walk(g, color, t, g->die, closed) != ILLEGAL)
            mask |= 1u << t;
    return mask;
}

/* ---- playing ---------------------------------------------------------- */

int ludo_init(LudoGame *g, const LudoRules *rules, unsigned seat_mask,
              int first)
{
    int c, t, seats = 0;
    for (c = 0; c < LUDO_SEATS; c++)
        seats += seat_mask >> c & 1u;
    if (seat_mask >> LUDO_SEATS || seats < 2)
        return -1;

    /* Clearing padding too lets callers compare whole states bytewise. */
    memset(g, 0, sizeof *g);
    g->rules = *rules;
    ludo_rules_clamp(&g->rules);
    if (seats < LUDO_SEATS)
        g->rules.teams = 0;

    for (c = 0; c < LUDO_SEATS; c++) {
        g->seated[c] = seat_mask >> c & 1u;
        for (t = 0; t < LUDO_TOKENS; t++)
            g->pos[c][t] = g->seated[c] && t < g->rules.start_out ? 0
                                                                  : LUDO_YARD;
    }
    first %= LUDO_SEATS;
    if (first < 0)
        first += LUDO_SEATS;
    while (!g->seated[first])
        first = (first + 1) % LUDO_SEATS;
    g->turn = (uint8_t)first;
    g->phase = LUDO_PH_ROLL;
    g->turn_no = 1;
    return 0;
}

/* In a team game a seat that is done keeps rolling for its partner. */
static int takes_turns(const LudoGame *g, int seat)
{
    return g->seated[seat] && (g->rules.teams || !g->rank[seat]);
}

static void await_roll(LudoGame *g)
{
    g->phase = LUDO_PH_ROLL;
    g->die = 0;
}

static void pass_turn(LudoGame *g)
{
    do
        g->turn = (uint8_t)((g->turn + 1) % LUDO_SEATS);
    while (!takes_turns(g, g->turn));
    g->turn_no++;
    g->sixes = 0;
    await_roll(g);
}

int ludo_roll(LudoGame *g, int die, LudoEvent *ev)
{
    LudoSeatStats *st;
    if (g->phase != LUDO_PH_ROLL || die < 1 || die > 6)
        return -1;

    memset(ev, 0, sizeof *ev);
    ev->flags = LUDO_EV_ROLL;
    ev->seat = g->turn;
    ev->color = (uint8_t)ludo_mover(g);
    ev->die = (uint8_t)die;

    st = &g->stats[g->turn];
    st->rolls++;
    if (die == 6) {
        st->sixes++;
        if (g->sixes < UINT8_MAX)
            g->sixes++;
    } else {
        g->sixes = 0;
    }

    if (g->rules.three_sixes && g->sixes == 3) {
        ev->flags |= LUDO_EV_VOID | LUDO_EV_NEXT;
        pass_turn(g);
        return 0;
    }
    g->die = (uint8_t)die;
    g->phase = LUDO_PH_MOVE;
    if (!ludo_legal(g)) {
        ev->flags |= LUDO_EV_NO_MOVE | LUDO_EV_NEXT;
        pass_turn(g);
    }
    return 0;
}

/* Send every opposing token on an unsafe square back to its yard. */
static void capture_on(LudoGame *g, int track, LudoEvent *ev)
{
    int c, t;
    if (track < 0 || ludo_is_safe(g, track))
        return;
    for (c = 0; c < LUDO_SEATS; c++) {
        if (ludo_same_side(g, c, ev->color))
            continue;
        for (t = 0; t < LUDO_TOKENS; t++) {
            if (ludo_track_index(c, g->pos[c][t]) != track)
                continue;
            ev->cap_color[ev->cap_count] = (uint8_t)c;
            ev->cap_token[ev->cap_count] = (uint8_t)t;
            ev->cap_from[ev->cap_count] = g->pos[c][t];
            ev->cap_count++;
            g->pos[c][t] = LUDO_YARD;
            g->stats[c].losses++;
        }
    }
    if (ev->cap_count) {
        ev->flags |= LUDO_EV_CAPTURE;
        g->has_captured[ev->color] = 1;
        g->stats[ev->color].captures += ev->cap_count;
    }
}

/* Free-for-all: ranks go out in finishing order, and once a single seat is
 * left it takes the last one. */
static uint32_t rank_seat(LudoGame *g, int color)
{
    int c, left = 0, last = 0;
    g->rank[color] = ++g->ranked;
    for (c = 0; c < LUDO_SEATS; c++) {
        if (g->seated[c] && !g->rank[c]) {
            last = c;
            left++;
        }
    }
    if (left > 1)
        return LUDO_EV_FINISHED;
    g->rank[last] = ++g->ranked;
    return LUDO_EV_FINISHED | LUDO_EV_OVER;
}

/* Teams: nobody is ranked until one side is done, because a seat that finishes
 * first may still be on the losing side. */
static uint32_t rank_teams(LudoGame *g, int color)
{
    int partner = ludo_partner(color);
    int a = (color + 1) % LUDO_SEATS, b = ludo_partner(a);
    int ahead;
    if (!is_done(g, partner))
        return 0;
    ahead = covered(g, a) != covered(g, b) ? covered(g, a) > covered(g, b)
                                           : a < b;
    g->rank[partner] = 1;
    g->rank[color] = 2;
    g->rank[ahead ? a : b] = 3;
    g->rank[ahead ? b : a] = 4;
    g->ranked = LUDO_SEATS;
    return LUDO_EV_FINISHED | LUDO_EV_OVER;
}

int ludo_move(LudoGame *g, int token, LudoEvent *ev)
{
    const LudoRules *r = &g->rules;
    int color, from, to, bonus;
    if (token < 0 || token >= LUDO_TOKENS || !(ludo_legal(g) >> token & 1u))
        return -1;

    color = ludo_mover(g);
    from = g->pos[color][token];
    to = ludo_target(g, color, token, g->die);

    memset(ev, 0, sizeof *ev);
    ev->flags = LUDO_EV_MOVE;
    ev->seat = g->turn;
    ev->color = (uint8_t)color;
    ev->token = (uint8_t)token;
    ev->from = (int8_t)from;
    ev->to = (int8_t)to;
    ev->die = g->die;

    g->pos[color][token] = (int8_t)to;
    g->stats[color].steps += from == LUDO_YARD ? 1u : g->die;
    if (from == LUDO_YARD)
        ev->flags |= LUDO_EV_RELEASE;
    capture_on(g, ludo_track_index(color, to), ev);
    if (to == LUDO_HOME) {
        ev->flags |= LUDO_EV_HOME;
        if (is_done(g, color))
            ev->flags |= r->teams ? rank_teams(g, color) : rank_seat(g, color);
    }

    bonus = g->die == 6 ||
            (r->bonus_capture && (ev->flags & LUDO_EV_CAPTURE)) ||
            (r->bonus_home && (ev->flags & LUDO_EV_HOME));
    if (ev->flags & LUDO_EV_OVER) {
        g->phase = LUDO_PH_OVER;
        g->die = 0;
        g->sixes = 0;
    } else if (bonus && takes_turns(g, g->turn)) {
        ev->flags |= LUDO_EV_AGAIN;
        await_roll(g);
    } else {
        ev->flags |= LUDO_EV_NEXT;
        pass_turn(g);
    }
    return 0;
}

/* ---- hashing ---------------------------------------------------------- */

typedef struct {
    uint32_t h;
} Fnv;

static void fnv_u8(Fnv *f, unsigned byte)
{
    f->h = (f->h ^ (byte & 0xFFu)) * UINT32_C(16777619);
}

/* Fields are fed one by one, in a fixed byte order, so that neither struct
 * padding nor endianness can make two peers disagree. Statistics are left out:
 * they do not influence play. */
uint32_t ludo_hash(const LudoGame *g)
{
    const LudoRules *r = &g->rules;
    Fnv f = {UINT32_C(2166136261)};
    int c, t, shift;

    fnv_u8(&f, r->release_on_one);
    fnv_u8(&f, r->safe_stars);
    fnv_u8(&f, r->blocks);
    fnv_u8(&f, r->bonus_capture);
    fnv_u8(&f, r->bonus_home);
    fnv_u8(&f, r->three_sixes);
    fnv_u8(&f, r->capture_to_enter);
    fnv_u8(&f, r->teams);
    fnv_u8(&f, r->tokens_to_win);
    fnv_u8(&f, r->start_out);
    for (c = 0; c < LUDO_SEATS; c++) {
        fnv_u8(&f, g->seated[c]);
        fnv_u8(&f, g->has_captured[c]);
        fnv_u8(&f, g->rank[c]);
        for (t = 0; t < LUDO_TOKENS; t++)
            fnv_u8(&f, (unsigned)(g->pos[c][t] - LUDO_YARD));
    }
    fnv_u8(&f, g->ranked);
    fnv_u8(&f, g->turn);
    fnv_u8(&f, g->phase);
    fnv_u8(&f, g->die);
    fnv_u8(&f, g->sixes);
    for (shift = 0; shift < 32; shift += 8)
        fnv_u8(&f, g->turn_no >> shift);
    return f.h;
}

/* ---- validation ------------------------------------------------------- */

/* Far beyond any real game, and far from where a counter would wrap. */
#define COUNT_LIMIT UINT32_C(1000000000)

static int valid_rules(const LudoRules *r)
{
    LudoRules clamped = *r;
    ludo_rules_clamp(&clamped);
    /* Every member is a uint8_t, so the struct has no padding to compare. */
    return memcmp(&clamped, r, sizeof clamped) == 0;
}

static int valid_stats(const LudoSeatStats *st)
{
    return st->rolls < COUNT_LIMIT && st->sixes <= st->rolls &&
           st->captures < COUNT_LIMIT && st->losses < COUNT_LIMIT &&
           st->steps < COUNT_LIMIT;
}

/* Ranges only: after this it is safe to index arrays with these fields. */
static int valid_ranges(const LudoGame *g)
{
    int c, t, seats = 0;
    for (c = 0; c < LUDO_SEATS; c++) {
        if (g->seated[c] > 1 || g->has_captured[c] > 1 ||
            g->rank[c] > LUDO_SEATS || !valid_stats(&g->stats[c]))
            return 0;
        for (t = 0; t < LUDO_TOKENS; t++)
            if (g->pos[c][t] < LUDO_YARD || g->pos[c][t] > LUDO_HOME)
                return 0;
        seats += g->seated[c];
    }
    return seats >= (g->rules.teams ? LUDO_SEATS : 2) &&
           g->ranked <= LUDO_SEATS && g->turn < LUDO_SEATS &&
           g->phase <= LUDO_PH_OVER && g->die <= 6 &&
           g->turn_no >= 1 && g->turn_no < COUNT_LIMIT;
}

static int valid_empty_seat(const LudoGame *g, int color)
{
    const LudoSeatStats *st = &g->stats[color];
    int t;
    for (t = 0; t < LUDO_TOKENS; t++)
        if (g->pos[color][t] != LUDO_YARD)
            return 0;
    return !g->has_captured[color] && !g->rank[color] && !st->rolls &&
           !st->sixes && !st->captures && !st->losses && !st->steps;
}

static int valid_seat(const LudoGame *g, int color)
{
    int t;
    if (!g->seated[color])
        return valid_empty_seat(g, color);
    if (ludo_home_count(g, color) > g->rules.tokens_to_win)
        return 0;
    /* Without a capture the home column cannot have been entered. */
    if (is_lapping(g, color))
        for (t = 0; t < LUDO_TOKENS; t++)
            if (g->pos[color][t] >= LUDO_COLUMN)
                return 0;
    return 1;
}

/* Opposing tokens never share a square unless it is safe. */
static int valid_squares(const LudoGame *g)
{
    int owner[LUDO_TRACK];
    int c, t, i;
    for (i = 0; i < LUDO_TRACK; i++)
        owner[i] = -1;
    for (c = 0; c < LUDO_SEATS; c++) {
        for (t = 0; t < LUDO_TOKENS; t++) {
            i = ludo_track_index(c, g->pos[c][t]);
            if (i < 0 || ludo_is_safe(g, i))
                continue;
            if (owner[i] >= 0 && !ludo_same_side(g, owner[i], c))
                return 0;
            owner[i] = c;
        }
    }
    return 1;
}

static int valid_ranks_free(const LudoGame *g)
{
    int over = g->phase == LUDO_PH_OVER;
    int c, seats = 0;
    unsigned seen = 0;
    for (c = 0; c < LUDO_SEATS; c++) {
        /* The last seat gets its rank by default, without being done. */
        int earned = g->rank[c] && !(over && g->rank[c] == g->ranked);
        if (!g->seated[c])
            continue;
        seats++;
        if (g->rank[c])
            seen |= 1u << (g->rank[c] - 1);
        if (is_done(g, c) != earned)
            return 0;
    }
    if (seen != (1u << g->ranked) - 1u) /* 1, 2, 3... without gaps */
        return 0;
    return over ? g->ranked == seats
                : g->ranked <= seats - 2 && !g->rank[g->turn];
}

static int valid_ranks_teams(const LudoGame *g)
{
    int side, wins = 0;
    for (side = 0; side < 2; side++) {
        int a = side, b = ludo_partner(side);
        int won = is_done(g, a) && is_done(g, b);
        wins += won;
        if (g->phase != LUDO_PH_OVER) {
            if (won || g->rank[a] || g->rank[b])
                return 0;
        } else {
            int hi = won ? 1 : 3;
            if (!(g->rank[a] == hi && g->rank[b] == hi + 1) &&
                !(g->rank[b] == hi && g->rank[a] == hi + 1))
                return 0;
        }
    }
    return g->phase == LUDO_PH_OVER ? wins == 1 && g->ranked == LUDO_SEATS
                                    : g->ranked == 0;
}

static int valid_die(const LudoGame *g)
{
    if (g->rules.three_sixes && g->sixes > 2)
        return 0;
    switch (g->phase) {
    case LUDO_PH_ROLL:
        return g->die == 0;
    case LUDO_PH_MOVE:
        return g->die >= 1 && (g->die == 6) == (g->sixes > 0) &&
               ludo_legal(g) != 0;
    default:
        return g->die == 0 && g->sixes == 0;
    }
}

int ludo_valid(const LudoGame *g)
{
    int c;
    if (!valid_rules(&g->rules) || !valid_ranges(g))
        return 0;
    for (c = 0; c < LUDO_SEATS; c++)
        if (!valid_seat(g, c))
            return 0;
    return g->seated[g->turn] && valid_squares(g) &&
           (g->rules.teams ? valid_ranks_teams(g) : valid_ranks_free(g)) &&
           valid_die(g);
}
