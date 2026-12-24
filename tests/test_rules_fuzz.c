/* Plays thousands of random games under random house rules and checks every
 * single action against a second, independently written model of the rules. */
#include "check.h"
#include "../src/engine.h"
#include "../src/rng.h"

#define ILLEGAL      (LUDO_YARD - 1)
#define GAMES        2500
#define ACTION_LIMIT 20000 /* the longest games need about 1500 */

static Rng rng;
static int longest;

/* A failing invariant would fail millions of times: report it once per game. */
static int broken;

static void expect(int ok, const char *what)
{
    if (ok || broken)
        return;
    broken = 1;
    printf("  broken invariant: %s\n", what);
}

/* ---- the model -------------------------------------------------------- */

static int square_of(int color, int pos)
{
    return pos >= 0 && pos <= 50 ? (13 * color + pos) % 52 : -1;
}

static int friends(const LudoGame *g, int a, int b)
{
    return a == b || (g->rules.teams && (a ^ b) == 2);
}

static int tokens_at(const LudoGame *g, int color, int pos)
{
    int t, n = 0;
    for (t = 0; t < 4; t++)
        n += g->pos[color][t] == pos;
    return n;
}

static int done(const LudoGame *g, int color)
{
    return tokens_at(g, color, 56) == g->rules.tokens_to_win;
}

static int laps(const LudoGame *g, int color)
{
    return g->rules.capture_to_enter && !g->has_captured[color];
}

static int walled(const LudoGame *g, int color, int square)
{
    int c;
    for (c = 0; c < 4; c++) {
        int pos = (square + 52 - 13 * c) % 52; /* seen from colour c */
        if (g->rules.blocks && pos <= 50 && tokens_at(g, c, pos) >= 2 &&
            !friends(g, c, color) && !done(g, c) && !laps(g, c))
            return 1;
    }
    return 0;
}

static int model_target(const LudoGame *g, int color, int token, int die)
{
    int from = g->pos[color][token], i, to = from;
    if (!g->seated[color] || done(g, color))
        return ILLEGAL;
    if (from < 0)
        return die == 6 || (die == 1 && g->rules.release_on_one) ? 0 : ILLEGAL;
    for (i = 1; i <= die; i++) {
        to = laps(g, color) ? (from + i) % 51 : from + i;
        if (to > 56 || (to <= 50 && walled(g, color, square_of(color, to))))
            return ILLEGAL;
    }
    return to;
}

static int model_mover(const LudoGame *g)
{
    return g->rules.teams && done(g, g->turn) ? g->turn ^ 2 : g->turn;
}

static int model_next_turn(const LudoGame *before, const LudoGame *after)
{
    int s = before->turn;
    do
        s = (s + 1) % 4;
    while (!after->seated[s] || (!after->rules.teams && after->rank[s]));
    return s;
}

/* ---- checks ----------------------------------------------------------- */

static void check_state(const LudoGame *g)
{
    int a, b, i, j;
    expect(ludo_valid(g), "ludo_valid accepts every reachable state");
    for (a = 0; a < 4; a++)
        for (b = a + 1; b < 4; b++)
            for (i = 0; i < 4 && !friends(g, a, b); i++)
                for (j = 0; j < 4; j++) {
                    int sq = square_of(a, g->pos[a][i]);
                    int safe = sq % 13 == 0 ||
                               (g->rules.safe_stars && sq % 13 == 8);
                    expect(sq < 0 || safe || sq != square_of(b, g->pos[b][j]),
                           "opponents never share an unsafe square");
                }
}

static void check_turn(const LudoGame *before, const LudoGame *g,
                       const LudoEvent *ev, int again)
{
    int over = (ev->flags & LUDO_EV_OVER) != 0;
    expect(!!(ev->flags & LUDO_EV_AGAIN) + !!(ev->flags & LUDO_EV_NEXT) + over
               == 1, "a turn goes on, passes or ends the game");
    expect(ev->seat == before->turn, "the event names the seat on turn");
    expect(ev->color == model_mover(before), "the event names the colour");
    expect(over == (g->phase == LUDO_PH_OVER), "OVER matches the phase");
    if (over)
        return;
    expect(!!(ev->flags & LUDO_EV_AGAIN) == again, "extra rolls are earned");
    expect(g->die == 0 && g->phase == LUDO_PH_ROLL, "the die is cleared");
    if (again) {
        expect(g->turn == before->turn && g->turn_no == before->turn_no,
               "an extra roll keeps the turn");
    } else {
        expect(g->turn == model_next_turn(before, g), "turns go clockwise");
        expect(g->turn_no == before->turn_no + 1 && g->sixes == 0,
               "a new turn starts fresh");
    }
}

static void check_roll(const LudoGame *before, const LudoGame *g, int die,
                       const LudoEvent *ev)
{
    int color = model_mover(before), t, sixes;
    unsigned mask = 0;
    expect(memcmp(before->pos, g->pos, sizeof g->pos) == 0,
           "rolling moves nothing");
    expect(ev->die == die && (ev->flags & LUDO_EV_ROLL), "the die is reported");
    for (t = 0; t < 4; t++)
        if (model_target(before, color, t, die) != ILLEGAL)
            mask |= 1u << t;
    sixes = die == 6 ? before->sixes + 1 : 0;
    if (g->rules.three_sixes && sixes == 3) {
        expect(ev->flags & LUDO_EV_VOID, "the third six is void");
    } else {
        expect(!(ev->flags & LUDO_EV_VOID), "only the third six is void");
        expect(!mask == !!(ev->flags & LUDO_EV_NO_MOVE), "NO_MOVE is right");
        if (mask) {
            expect(g->phase == LUDO_PH_MOVE && g->die == die &&
                   g->turn == before->turn, "the roll waits for a choice");
            expect(ludo_legal(g) == mask, "the legal mask matches the model");
            return;
        }
    }
    expect(ludo_legal(g) == 0, "nothing is legal while waiting for a roll");
    check_turn(before, g, ev, 0);
}

static void check_move(const LudoGame *before, const LudoGame *g, int token,
                       const LudoEvent *ev)
{
    int color = model_mover(before), c, t, i, caps = 0, again;
    int from = before->pos[color][token];
    int to = model_target(before, color, token, before->die);
    int sq = square_of(color, to);
    int safe = sq < 0 || sq % 13 == 0 || (g->rules.safe_stars && sq % 13 == 8);

    expect(ev->token == token && ev->from == from && ev->to == to &&
           ev->die == before->die, "the move is reported");
    for (c = 0; c < 4; c++) {
        for (t = 0; t < 4; t++) {
            int want = before->pos[c][t];
            if (c == color && t == token) {
                want = to;
            } else if (!safe && !friends(g, c, color) &&
                       square_of(c, want) == sq) {
                for (i = 0; i < ev->cap_count; i++)
                    if (ev->cap_color[i] == c && ev->cap_token[i] == t &&
                        ev->cap_from[i] == want)
                        break;
                expect(i < ev->cap_count, "every capture is reported");
                want = -1;
                caps++;
            }
            expect(g->pos[c][t] == want, "tokens end up where they should");
        }
    }
    expect(caps == ev->cap_count, "no capture is invented");
    expect(!!(ev->flags & LUDO_EV_CAPTURE) == (caps > 0), "CAPTURE is right");
    expect(!!(ev->flags & LUDO_EV_RELEASE) == (from == -1), "RELEASE is right");
    expect(!!(ev->flags & LUDO_EV_HOME) == (to == 56), "HOME is right");
    expect(g->has_captured[color] == (before->has_captured[color] || caps),
           "captures are remembered");
    again = (before->die == 6 || (caps && g->rules.bonus_capture) ||
             (to == 56 && g->rules.bonus_home)) &&
            (g->rules.teams || !done(g, before->turn));
    check_turn(before, g, ev, again);
}

static void check_illegal_calls(LudoGame *g)
{
    LudoGame before;
    LudoEvent ev;
    int i;
    memcpy(&before, g, sizeof before);
    for (i = -2; i <= 9; i++) {
        if (g->phase != LUDO_PH_ROLL || i < 1 || i > 6)
            expect(ludo_roll(g, i, &ev) == -1, "illegal rolls are refused");
        if (g->phase != LUDO_PH_MOVE || i < 0 || i > 3 ||
            !(ludo_legal(g) >> i & 1u))
            expect(ludo_move(g, i, &ev) == -1, "illegal moves are refused");
    }
    expect(memcmp(&before, g, sizeof before) == 0,
           "illegal calls change nothing");
}

static void check_result(const LudoGame *g)
{
    int c, seats = 0, best = 0;
    for (c = 0; c < 4; c++) {
        seats += g->seated[c];
        if (g->rank[c] == 1)
            best = c;
    }
    expect(g->ranked == seats, "everybody has a rank");
    expect(done(g, best), "the winner is home");
    if (g->rules.teams)
        expect(g->rank[best ^ 2] == 2, "the winner's partner is second");
    for (c = 0; c < 4; c++)
        expect((ludo_progress(g, c) == 100) == (g->seated[c] && done(g, c)),
               "progress is 100 only when done");
}

/* ---- games ------------------------------------------------------------ */

static void random_rules(LudoRules *r)
{
    r->release_on_one = (uint8_t)rng_below(&rng, 2);
    r->safe_stars = (uint8_t)rng_below(&rng, 2);
    r->blocks = (uint8_t)rng_below(&rng, 2);
    r->bonus_capture = (uint8_t)rng_below(&rng, 2);
    r->bonus_home = (uint8_t)rng_below(&rng, 2);
    r->three_sixes = (uint8_t)rng_below(&rng, 2);
    r->capture_to_enter = (uint8_t)rng_below(&rng, 2);
    r->teams = (uint8_t)rng_below(&rng, 2);
    r->tokens_to_win = (uint8_t)(1 + rng_below(&rng, 4));
    r->start_out = (uint8_t)rng_below(&rng, 5);
}

/* `style` 0 picks any legal token. 1 always takes the lowest and 2 the highest
 * number: stubborn players, who find every way to keep a game from ending. */
static int pick_token(const LudoGame *g, int style)
{
    unsigned mask = ludo_legal(g);
    int t = style == 1 ? 0 : style == 2 ? 3 : (int)rng_below(&rng, 4);
    while (!(mask >> t & 1u))
        t = style == 2 ? t - 1 : (t + 1) % 4;
    return t;
}

/* Advance g by one action, checking everything on the way. `twin` receives
 * the same inputs, like a peer on the network. */
static void step(LudoGame *g, LudoGame *twin, int style)
{
    LudoGame before;
    LudoEvent ev, twin_ev;
    memcpy(&before, g, sizeof before);
    if (g->phase == LUDO_PH_ROLL) {
        int die = rng_die(&rng);
        expect(ludo_roll(g, die, &ev) == 0, "a roll is accepted");
        expect(ludo_roll(twin, die, &twin_ev) == 0, "the twin follows");
        check_roll(&before, g, die, &ev);
    } else {
        int token = pick_token(g, style);
        expect(ludo_move(g, token, &ev) == 0, "a legal move is accepted");
        expect(ludo_move(twin, token, &twin_ev) == 0, "the twin follows");
        check_move(&before, g, token, &ev);
    }
    expect(memcmp(&ev, &twin_ev, sizeof ev) == 0, "twins see the same event");
    expect(ludo_hash(g) == ludo_hash(twin), "twins agree on the hash");
    check_state(g);
}

static void random_games_obey_the_rules(void)
{
    int n;
    rng_seed(&rng, 20240229);
    for (n = 0; n < GAMES; n++) {
        LudoRules rules;
        LudoGame g, twin;
        unsigned mask;
        int first = (int)rng_below(&rng, 4), style = n % 3, actions = 0;
        do
            mask = rng_below(&rng, 16);
        while (!(mask & (mask - 1)));
        random_rules(&rules);
        broken = 0;
        expect(ludo_init(&g, &rules, mask, first) == 0, "init succeeds");
        expect(ludo_init(&twin, &rules, mask, first) == 0, "init succeeds");
        check_state(&g);
        while (g.phase != LUDO_PH_OVER && !broken) {
            if (rng_below(&rng, 8) == 0)
                check_illegal_calls(&g);
            step(&g, &twin, style);
            expect(++actions < ACTION_LIMIT, "the game ends");
        }
        if (!broken) {
            check_illegal_calls(&g);
            check_result(&g);
            expect(memcmp(&g, &twin, sizeof g) == 0, "twins end up equal");
        }
        if (actions > longest)
            longest = actions;
        CHECK(!broken);
        if (broken) {
            printf("  in game %d\n", n);
            return;
        }
    }
    printf("       %d games, longest %d actions\n", GAMES, longest);
}

/* Damage a random byte of a state. Whatever ludo_valid lets through must be
 * playable to the end: that is the promise made to saves and the network. */
static void corrupted_states_are_refused_or_playable(void)
{
    int n, accepted = 0;
    rng_seed(&rng, 99);
    for (n = 0; n < 1500; n++) {
        LudoRules rules;
        LudoGame g, twin;
        LudoEvent ev;
        int i, warmup = (int)rng_below(&rng, 300), actions = 0;
        random_rules(&rules);
        broken = 0;
        ludo_init(&g, &rules, 0xF, 0);
        for (i = 0; i < warmup && g.phase != LUDO_PH_OVER; i++) {
            if (g.phase == LUDO_PH_ROLL)
                ludo_roll(&g, rng_die(&rng), &ev);
            else
                ludo_move(&g, pick_token(&g, 0), &ev);
        }
        for (i = 0; i < 40; i++) {
            LudoGame bad;
            uint32_t at = rng_below(&rng, (uint32_t)sizeof bad);
            memcpy(&bad, &g, sizeof bad);
            ((unsigned char *)&bad)[at] ^= (unsigned char)(1 + rng_below(&rng,
                                                                         255));
            if (!ludo_valid(&bad))
                continue;
            accepted++;
            if (i)  /* one play-out per game is plenty */
                continue;
            memcpy(&twin, &bad, sizeof twin);
            while (bad.phase != LUDO_PH_OVER && !broken) {
                step(&bad, &twin, 0);
                expect(++actions < ACTION_LIMIT, "the game ends");
            }
        }
        CHECK(!broken);
    }
    CHECK(accepted > 0);
}

int main(void)
{
    RUN(random_games_obey_the_rules);
    RUN(corrupted_states_are_refused_or_playable);
    return CHECK_REPORT("rules fuzz");
}
