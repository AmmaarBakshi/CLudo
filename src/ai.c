/* ai.c - the computer players.
 *
 * Every level sees only the public state and the die it has already rolled.
 * All rules questions go to the engine, so house rules need no special care
 * here beyond judging what they make worthwhile.
 */
#include "ai.h"

#include <stdio.h>
#include <string.h>

const char *const ai_level_name[AI_LEVELS] = {"Easy", "Medium", "Hard"};

/* Outcome of moving `token`: the state in *after, what happened in *ev. */
static int try_move(const LudoGame *g, int token, LudoGame *after,
                    LudoEvent *ev)
{
    *after = *g;
    return ludo_move(after, token, ev) == 0;
}

/* Legal tokens, but only one of those standing on the same square: moving any
 * of them leads to the same position. */
static unsigned distinct_moves(const LudoGame *g)
{
    const int8_t *pos = g->pos[ludo_mover(g)];
    unsigned mask = ludo_legal(g);
    int t, o;
    for (t = 1; t < LUDO_TOKENS; t++)
        for (o = 0; o < t; o++)
            if (pos[o] == pos[t])
                mask &= ~(1u << t);
    return mask;
}

static int is_sheltered(const LudoGame *g, int color, int pos)
{
    int track = ludo_track_index(color, pos);
    return track < 0 || ludo_is_safe(g, track);
}

/* ---- easy and medium -------------------------------------------------- */

static int choose_random(unsigned mask, Rng *rng)
{
    int t, n = 0, pick;
    for (t = 0; t < LUDO_TOKENS; t++)
        n += mask >> t & 1u;
    pick = (int)rng_below(rng, (uint32_t)n);
    for (t = 0; t < LUDO_TOKENS; t++)
        if ((mask >> t & 1u) && pick-- == 0)
            break;
    return t;
}

/* Plays at random, but now and then notices a capture or a way home. */
static int choose_easy(const LudoGame *g, unsigned mask, Rng *rng)
{
    LudoGame after;
    LudoEvent ev;
    int t;
    if (rng_below(rng, 4) == 0)
        for (t = 0; t < LUDO_TOKENS; t++)
            if (try_move(g, t, &after, &ev) &&
                (ev.flags & (LUDO_EV_CAPTURE | LUDO_EV_HOME)))
                return t;
    return choose_random(mask, rng);
}

/* A fixed order of priorities that only looks at the move itself, never at
 * who might strike back. */
static int medium_score(const LudoGame *g, const LudoEvent *ev)
{
    int score = ev->from, i;
    for (i = 0; i < ev->cap_count; i++)
        score += 200 + ev->cap_from[i];
    if (ev->flags & LUDO_EV_HOME)
        score += 180;
    if (ev->flags & LUDO_EV_RELEASE)
        score += 150;
    else if (is_sheltered(g, ev->color, ev->from))
        score -= 40;
    if (is_sheltered(g, ev->color, ev->to))
        score += 60;
    return score;
}

static int choose_medium(const LudoGame *g, Rng *rng)
{
    LudoGame after;
    LudoEvent ev;
    int t, score, best_score = 0;
    unsigned best = 0;
    for (t = 0; t < LUDO_TOKENS; t++) {
        if (!try_move(g, t, &after, &ev))
            continue;
        score = medium_score(g, &ev);
        if (!best || score > best_score) {
            best = 0;
            best_score = score;
        }
        if (score == best_score)
            best |= 1u << t;
    }
    return choose_random(best, rng);
}

/* ---- hard: who can hit what ------------------------------------------- */

/* The furthest two rolls can take a token, the first of them a six. */
#define TWO_ROLLS 12

/* Squares each colour can land on, one bit per square of the shared track,
 * and the opposing blocks in its way. */
typedef struct {
    uint64_t first[LUDO_SEATS][7];  /* with this roll                      */
    uint64_t second[LUDO_SEATS][7]; /* with this roll after an opening six */
    uint64_t any[LUDO_SEATS];       /* all of the above together           */
    int block_at[LUDO_SEATS][LUDO_TOKENS]; /* steps to it, 0 = none near   */
} Reach;

static uint64_t track_bit(int color, int pos)
{
    int track = ludo_track_index(color, pos);
    return track < 0 ? 0 : UINT64_C(1) << track;
}

static int is_done(const LudoGame *g, int color)
{
    return ludo_home_count(g, color) >= g->rules.tokens_to_win;
}

/* The engine lets no colour form a block that is done or still lapping. */
static int may_block(const LudoGame *g, int color)
{
    return g->rules.blocks && !is_done(g, color) &&
           !(g->rules.capture_to_enter && !g->has_captured[color]);
}

/* Squares held by two tokens of one colour: closed to its opponents. */
static uint64_t squares_blocked_by(const LudoGame *g, int color)
{
    uint64_t seen = 0, twice = 0;
    int t;
    if (!may_block(g, color))
        return 0;
    for (t = 0; t < LUDO_TOKENS; t++) {
        uint64_t bit = track_bit(color, g->pos[color][t]);
        twice |= seen & bit;
        seen |= bit;
    }
    return twice;
}

/* Walk one token as far as two rolls can take it. Doing it step by step once
 * is much cheaper than asking ludo_target() about every roll. */
static void add_reach(const LudoGame *g, int color, int token,
                      uint64_t closed, Reach *r)
{
    int start = ludo_track_index(color, 0);
    int pos = g->pos[color][token], step = 1;
    if (pos == LUDO_YARD) {
        pos = 0;
        r->first[color][6] |= UINT64_C(1) << start;
        if (g->rules.release_on_one)
            r->first[color][1] |= UINT64_C(1) << start;
        step = 7; /* the six is spent on leaving the yard */
    }
    for (; step <= TWO_ROLLS && pos < LUDO_COLUMN; step++) {
        uint64_t bit;
        pos = ludo_next_pos(g, color, pos);
        if (pos >= LUDO_COLUMN)
            return; /* off the shared track, out of everybody's way */
        bit = UINT64_C(1) << (start + pos) % LUDO_TRACK;
        if (bit & closed) {
            r->block_at[color][token] = step;
            return;
        }
        if (step <= 6)
            r->first[color][step] |= bit;
        else
            r->second[color][step - 6] |= bit;
    }
}

static void find_reach(const LudoGame *g, Reach *r)
{
    uint64_t block[LUDO_SEATS];
    int c, o, t, die;
    memset(r, 0, sizeof *r);
    for (c = 0; c < LUDO_SEATS; c++)
        block[c] = squares_blocked_by(g, c);
    for (c = 0; c < LUDO_SEATS; c++) {
        uint64_t closed = 0;
        if (!g->seated[c] || is_done(g, c))
            continue;
        for (o = 0; o < LUDO_SEATS; o++)
            if (!ludo_same_side(g, o, c))
                closed |= block[o];
        for (t = 0; t < LUDO_TOKENS; t++)
            add_reach(g, c, t, closed, r);
        /* After a six with one token, another may use the second roll. */
        for (die = 1; die <= 6; die++) {
            r->second[c][die] |= r->first[c][die];
            r->any[c] |= r->second[c][die];
        }
    }
}

/* Chance that an opponent lands on this token before its owner moves again. */
static double hit_chance(const LudoGame *g, const Reach *r, int color, int pos)
{
    uint64_t bit = track_bit(color, pos);
    double survives = 1.0;
    int c, die;
    if (is_sheltered(g, color, pos))
        return 0.0;
    for (c = 0; c < LUDO_SEATS; c++) {
        int one = 0, two = 0;
        if (!(r->any[c] & bit) || ludo_same_side(g, c, color))
            continue;
        for (die = 1; die <= 6; die++) {
            one += (r->first[c][die] & bit) != 0;
            two += (r->second[c][die] & bit) != 0;
        }
        if (r->first[c][6] & bit)
            two = 0; /* the six already hits */
        survives *= 1.0 - (6 * one + two) / 36.0;
    }
    return 1.0 - survives;
}

/* ---- hard: judging a position ------------------------------------------ */

/* In units of one square of progress. Tuned by self-play, which found no use
 * for extra credit in the home column or at home: progress says it already. */
typedef struct {
    double out;          /* having left the yard                            */
    double spare;        /* factor for tokens not needed to win             */
    double danger_now;   /* weight of a threat that comes first             */
    double danger_later; /* ...of one its victim can still answer           */
    double blocked;      /* standing right behind a lasting block, and...   */
    double gate;         /* ...having to pass where one is likely to form;
                            both are shared out among the rivals            */
    double licence;      /* having made the capture that opens the column   */
    double won;          /* being done: outweighs everything on the board   */
    double rival;        /* weight of each opponent when there are several  */
} Weights;

static const Weights tuned = {
    .out = 25.0,
    .spare = 0.45,
    .danger_now = 0.9,
    .danger_later = 0.5,
    .blocked = 80.0,
    .gate = 20.0,
    .licence = 25.0,
    .won = 400.0,
    .rival = 0.5
};

/* When everybody can win without two of their tokens, blocks made of the spare
 * ones stay shut for most of the game. Otherwise they soon dissolve and are
 * not worth worrying about. */
static int blocks_last(const LudoGame *g)
{
    return g->rules.blocks && g->rules.tokens_to_win <= LUDO_TOKENS - 2;
}

/* Start squares still ahead of a token whose owners have two tokens on them,
 * or in the yard and thus soon on them. */
static int gates_ahead(const LudoGame *g, int color, int pos)
{
    int c, t, gates = 0;
    for (c = 0; c < LUDO_SEATS; c++) {
        int waiting = 0;
        int gate = (ludo_track_index(c, 0) - ludo_track_index(color, 0) +
                    LUDO_TRACK) % LUDO_TRACK;
        if (!g->seated[c] || ludo_same_side(g, c, color) || pos >= gate ||
            !may_block(g, c))
            continue;
        for (t = 0; t < LUDO_TOKENS; t++)
            waiting += g->pos[c][t] <= 0;
        gates += waiting >= 2;
    }
    return gates;
}

/* What opposing blocks cost a token in time. */
static double block_cost(const LudoGame *g, const Weights *w, const Reach *r,
                         int color, int token)
{
    int block = r->block_at[color][token], c, rivals = 0;
    double cost = w->gate * gates_ahead(g, color, g->pos[color][token]);
    if (block)
        cost += w->blocked * (TWO_ROLLS + 1 - block) / TWO_ROLLS;
    for (c = 0; c < LUDO_SEATS; c++)
        rivals += g->seated[c] && !ludo_same_side(g, c, color);
    return cost / rivals;
}

static double judge_color(const LudoGame *g, const Weights *w, const Reach *r,
                          int color)
{
    double danger = color == ludo_mover(g) ? w->danger_later : w->danger_now;
    double sum = 0.0;
    int t, o;
    for (t = 0; t < LUDO_TOKENS; t++) {
        int pos = g->pos[color][t], ahead = 0;
        double worth = pos == LUDO_YARD ? 0.0 : pos + w->out;
        worth *= 1.0 - danger * hit_chance(g, r, color, pos);
        if (blocks_last(g))
            worth -= block_cost(g, w, r, color, t);
        for (o = 0; o < LUDO_TOKENS; o++)
            ahead += g->pos[color][o] > pos ||
                     (g->pos[color][o] == pos && o < t);
        sum += ahead < g->rules.tokens_to_win ? worth : worth * w->spare;
    }
    if (g->rules.capture_to_enter && g->has_captured[color])
        sum += w->licence;
    if (is_done(g, color))
        sum += w->won;
    return sum;
}

static void judge(const LudoGame *g, const Weights *w,
                  double score[LUDO_SEATS])
{
    Reach r;
    int c;
    find_reach(g, &r);
    for (c = 0; c < LUDO_SEATS; c++)
        score[c] = g->seated[c] ? judge_color(g, w, &r, c) : 0.0;
}

/* How good these scores are for one colour and its side. */
static double balance(const LudoGame *g, const Weights *w,
                      const double score[LUDO_SEATS], int color)
{
    double own = 0.0, others = 0.0;
    int c, rivals = 0;
    for (c = 0; c < LUDO_SEATS; c++) {
        if (ludo_same_side(g, c, color)) {
            own += score[c];
        } else if (g->seated[c]) {
            others += score[c];
            rivals++;
        }
    }
    if (rivals > 1 && !g->rules.teams)
        others *= w->rival;
    return own - others;
}

/* ---- hard: one roll of look-ahead -------------------------------------- */

static double judge_for(const LudoGame *g, const Weights *w, int color)
{
    double score[LUDO_SEATS];
    judge(g, w, score);
    return balance(g, w, score, color);
}

/* The seat on turn has rolled and picks the move it likes best itself. What is
 * that worth to `color`? */
static double value_after_reply(const LudoGame *g, const Weights *w, int color)
{
    unsigned mask = distinct_moves(g);
    double score[LUDO_SEATS], best = 0.0, value = 0.0;
    int t, mover = ludo_mover(g), found = 0;
    for (t = 0; t < LUDO_TOKENS; t++) {
        LudoGame after = *g;
        LudoEvent ev;
        double liked;
        if (!(mask >> t & 1u))
            continue;
        ludo_move(&after, t, &ev);
        judge(&after, w, score);
        liked = balance(g, w, score, mover);
        if (!found || liked > best) {
            best = liked;
            value = balance(g, w, score, color);
            found = 1;
        }
    }
    return value;
}

/* Average over the next roll, whoever makes it. */
static double value_of_position(const LudoGame *g, const Weights *w, int color)
{
    double sum = 0.0, idle = 0.0;
    int die, judged_idle = 0;
    if (g->phase == LUDO_PH_OVER)
        return judge_for(g, w, color);
    for (die = 1; die <= 6; die++) {
        LudoGame rolled = *g;
        LudoEvent ev;
        ludo_roll(&rolled, die, &ev);
        if (rolled.phase == LUDO_PH_MOVE) {
            sum += value_after_reply(&rolled, w, color);
            continue;
        }
        /* Every roll without a move leaves the same position behind. */
        if (!judged_idle) {
            idle = judge_for(&rolled, w, color);
            judged_idle = 1;
        }
        sum += idle;
    }
    return sum / 6.0;
}

static int choose_best(const LudoGame *g, const Weights *w)
{
    unsigned mask = distinct_moves(g);
    double best_value = 0.0;
    int t, best = -1, color = ludo_mover(g);
    for (t = 0; t < LUDO_TOKENS; t++) {
        LudoGame after = *g;
        LudoEvent ev;
        double value;
        if (!(mask >> t & 1u))
            continue;
        ludo_move(&after, t, &ev);
        value = value_of_position(&after, w, color);
        if (best < 0 || value > best_value) {
            best = t;
            best_value = value;
        }
    }
    return best;
}

/* ---- hints ------------------------------------------------------------- */

/* Name of an unsheltered opponent this token could hit with its next roll, or
 * NULL. */
static const char *prey_of(const LudoGame *g, int color, int token)
{
    int die, c, t;
    for (die = 1; die <= 6; die++) {
        int to = ludo_target(g, color, token, die);
        uint64_t bit = track_bit(color, to);
        if (is_sheltered(g, color, to))
            continue;
        for (c = 0; c < LUDO_SEATS; c++)
            for (t = 0; t < LUDO_TOKENS; t++)
                if (!ludo_same_side(g, c, color) &&
                    track_bit(c, g->pos[c][t]) == bit)
                    return ludo_color_name[c];
    }
    return NULL;
}

/* The most telling thing about a move, phrased to follow "Token 2 ...". */
static void explain(const LudoGame *g, const LudoGame *after,
                    const LudoEvent *ev, char *why, size_t cap)
{
    unsigned mask = ludo_legal(g);
    int track = ludo_track_index(ev->color, ev->to);
    const char *prey = prey_of(after, ev->color, ev->token);
    double risk, new_risk;
    Reach r;

    find_reach(g, &r);
    risk = hit_chance(g, &r, ev->color, ev->from);
    find_reach(after, &r);
    new_risk = hit_chance(after, &r, ev->color, ev->to);

    if (ev->cap_count == 1)
        snprintf(why, cap, "captures %s", ludo_color_name[ev->cap_color[0]]);
    else if (ev->cap_count > 1)
        snprintf(why, cap, "captures %d tokens", ev->cap_count);
    else if (ev->flags & LUDO_EV_HOME)
        snprintf(why, cap, "gets home");
    else if (ev->flags & LUDO_EV_RELEASE)
        snprintf(why, cap, "leaves the yard");
    else if (risk > 0.1 && new_risk < risk / 2)
        snprintf(why, cap, "escapes danger");
    else if (ev->from < LUDO_COLUMN && ev->to >= LUDO_COLUMN)
        snprintf(why, cap, "enters the home column");
    else if (track >= 0 && ludo_is_safe(g, track))
        snprintf(why, cap, ludo_is_star(track) ? "reaches a star"
                                               : "reaches a safe square");
    else if (squares_blocked_by(after, ev->color) &
             track_bit(ev->color, ev->to))
        snprintf(why, cap, "forms a block");
    else if (!(mask & (mask - 1)))
        snprintf(why, cap, "is the only one that can move");
    else if (prey)
        snprintf(why, cap, "closes in on %s", prey);
    else if (new_risk > 0.0)
        snprintf(why, cap, "gains ground");
    else
        snprintf(why, cap, "stays out of reach");
}

/* ---- interface --------------------------------------------------------- */

int ai_choose(const LudoGame *g, AiLevel level, Rng *rng)
{
    unsigned mask = ludo_legal(g);
    if (!mask)
        return -1;
    if (!(mask & (mask - 1))) /* a single choice needs no thought */
        return choose_random(mask, rng);
    switch (level) {
    case AI_EASY:
        return choose_easy(g, mask, rng);
    case AI_MEDIUM:
        return choose_medium(g, rng);
    default:
        return choose_best(g, &tuned);
    }
}

int ai_hint(const LudoGame *g, char *why, int cap)
{
    LudoGame after;
    LudoEvent ev;
    int token = ludo_legal(g) ? choose_best(g, &tuned) : -1;
    if (cap <= 0)
        return token;
    why[0] = '\0';
    if (token >= 0 && try_move(g, token, &after, &ev))
        explain(g, &after, &ev, why, (size_t)cap);
    return token;
}
