#include "check.h"
#include "../src/engine.h"

#define ILLEGAL (LUDO_YARD - 1)
#define ALL     0xFu
#define R       LUDO_RED
#define G       LUDO_GREEN
#define Y       LUDO_YELLOW
#define B       LUDO_BLUE

static LudoGame g;
static LudoEvent ev;

/* A game of the classic rules with everybody in the yard and RED to roll. */
static void fresh(unsigned mask)
{
    LudoRules r;
    ludo_rules_classic(&r);
    CHECK_INT(ludo_init(&g, &r, mask, R), 0);
}

static void put(int color, int a, int b, int c, int d)
{
    g.pos[color][0] = (int8_t)a;
    g.pos[color][1] = (int8_t)b;
    g.pos[color][2] = (int8_t)c;
    g.pos[color][3] = (int8_t)d;
}

/* Roll and move; returns the event flags of the move. */
static uint32_t play(int die, int token)
{
    CHECK_INT(ludo_roll(&g, die, &ev), 0);
    CHECK_INT(ludo_move(&g, token, &ev), 0);
    return ev.flags;
}

static int has(uint32_t flags, uint32_t want)
{
    return (flags & want) == want;
}

/* ---- board ------------------------------------------------------------ */

static void track_geometry(void)
{
    static const int stars[] = {8, 21, 34, 47}, starts[] = {0, 13, 26, 39};
    int i, n = 0;
    CHECK_INT(ludo_track_index(R, 0), 0);
    CHECK_INT(ludo_track_index(G, 0), 13);
    CHECK_INT(ludo_track_index(Y, 0), 26);
    CHECK_INT(ludo_track_index(B, 0), 39);
    CHECK_INT(ludo_track_index(R, 50), 50);
    CHECK_INT(ludo_track_index(G, 50), 11);
    CHECK_INT(ludo_track_index(B, 13), 0);
    CHECK_INT(ludo_track_index(R, LUDO_YARD), -1);
    CHECK_INT(ludo_track_index(R, LUDO_COLUMN), -1);
    CHECK_INT(ludo_track_index(R, LUDO_HOME), -1);
    CHECK_INT(ludo_track_index(4, 0), -1);
    for (i = 0; i < 4; i++) {
        CHECK(ludo_is_star(stars[i]));
        CHECK(ludo_is_start(starts[i]));
    }
    for (i = -5; i < 60; i++)
        n += ludo_is_star(i) + ludo_is_start(i);
    CHECK_INT(n, 8);
}

static void safe_squares_follow_the_star_rule(void)
{
    fresh(ALL);
    CHECK(ludo_is_safe(&g, 0) && ludo_is_safe(&g, 21));
    CHECK(!ludo_is_safe(&g, 1) && !ludo_is_safe(&g, -1));
    g.rules.safe_stars = 0;
    CHECK(ludo_is_safe(&g, 39) && !ludo_is_safe(&g, 21));
}

static void one_step_at_a_time(void)
{
    fresh(ALL);
    CHECK_INT(ludo_next_pos(&g, R, LUDO_YARD), 0);
    CHECK_INT(ludo_next_pos(&g, R, 0), 1);
    CHECK_INT(ludo_next_pos(&g, R, 50), 51);
    CHECK_INT(ludo_next_pos(&g, R, 55), LUDO_HOME);
    CHECK_INT(ludo_next_pos(&g, R, LUDO_HOME), LUDO_HOME);
}

static void sides(void)
{
    fresh(ALL);
    CHECK_INT(ludo_partner(R), Y);
    CHECK_INT(ludo_partner(B), G);
    CHECK(ludo_same_side(&g, R, R) && !ludo_same_side(&g, R, Y));
    g.rules.teams = 1;
    CHECK(ludo_same_side(&g, R, Y) && ludo_same_side(&g, B, G));
    CHECK(!ludo_same_side(&g, R, G));
}

/* ---- setup ------------------------------------------------------------ */

static void presets(void)
{
    LudoRules r;
    ludo_rules_classic(&r);
    CHECK(r.safe_stars && r.blocks && r.bonus_capture && r.bonus_home);
    CHECK(r.three_sixes && !r.release_on_one && !r.capture_to_enter);
    CHECK_INT(r.tokens_to_win, 4);
    CHECK_INT(r.start_out, 0);
    ludo_rules_quick(&r);
    CHECK(r.release_on_one && r.blocks);
    CHECK_INT(r.tokens_to_win, 2);
    CHECK_INT(r.start_out, 1);
    ludo_rules_master(&r);
    CHECK(r.capture_to_enter && r.three_sixes);
    CHECK_INT(r.tokens_to_win, 4);
}

static void clamping(void)
{
    LudoRules r;
    memset(&r, 0xFF, sizeof r);
    ludo_rules_clamp(&r);
    CHECK_INT(r.teams, 1);
    CHECK_INT(r.release_on_one, 1);
    CHECK_INT(r.tokens_to_win, 4);
    CHECK_INT(r.start_out, 4);
    memset(&r, 0, sizeof r);
    ludo_rules_clamp(&r);
    CHECK_INT(r.tokens_to_win, 1);
    CHECK_INT(r.start_out, 0);
}

static void init_checks_the_seat_mask(void)
{
    static const unsigned bad[] = {0, 1, 2, 4, 8, 0x11, 0x1F};
    LudoRules r;
    LudoGame before;
    size_t i;
    fresh(ALL);
    memcpy(&before, &g, sizeof g);
    ludo_rules_classic(&r);
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK_INT(ludo_init(&g, &r, bad[i], 0), -1);
    CHECK(memcmp(&before, &g, sizeof g) == 0);
}

static void init_picks_the_first_seat_clockwise(void)
{
    LudoRules r;
    ludo_rules_classic(&r);
    ludo_init(&g, &r, 1u << G | 1u << B, R);
    CHECK_INT(g.turn, G);
    ludo_init(&g, &r, 1u << G | 1u << B, Y);
    CHECK_INT(g.turn, B);
    ludo_init(&g, &r, 1u << R | 1u << G, B);
    CHECK_INT(g.turn, R);
    ludo_init(&g, &r, ALL, 6);
    CHECK_INT(g.turn, Y);
    ludo_init(&g, &r, ALL, -1);
    CHECK_INT(g.turn, B);
    CHECK_INT(g.turn_no, 1);
    CHECK_INT(g.phase, LUDO_PH_ROLL);
}

static void init_applies_and_clamps_rules(void)
{
    LudoRules r;
    ludo_rules_classic(&r);
    r.teams = 1;
    r.start_out = 2;
    ludo_init(&g, &r, 0x7, R);
    CHECK_INT(g.rules.teams, 0);
    CHECK_INT(g.pos[G][1], 0);
    CHECK_INT(g.pos[G][2], LUDO_YARD);
    CHECK_INT(g.pos[B][0], LUDO_YARD); /* nobody sits there */
    CHECK(ludo_valid(&g));
    r.start_out = 9;
    ludo_init(&g, &r, ALL, R);
    CHECK_INT(g.rules.teams, 1);
    CHECK_INT(g.pos[B][3], 0);
    CHECK(ludo_valid(&g));
}

/* ---- rolling and turns ------------------------------------------------ */

static void a_six_brings_a_token_out(void)
{
    int die;
    fresh(ALL);
    for (die = 1; die <= 5; die++)
        CHECK_INT(ludo_target(&g, R, 0, die), ILLEGAL);
    CHECK_INT(ludo_target(&g, R, 0, 6), 0);
    CHECK(has(play(6, 2), LUDO_EV_MOVE | LUDO_EV_RELEASE | LUDO_EV_AGAIN));
    CHECK_INT(ev.from, LUDO_YARD);
    CHECK_INT(ev.to, 0);
    CHECK_INT(ev.token, 2);
    CHECK_INT(g.pos[R][2], 0);
    CHECK_INT(g.turn, R);
}

static void a_one_releases_only_by_house_rule(void)
{
    fresh(ALL);
    g.rules.release_on_one = 1;
    CHECK_INT(ludo_target(&g, R, 0, 1), 0);
    CHECK_INT(ludo_target(&g, R, 0, 2), ILLEGAL);
    CHECK(has(play(1, 0), LUDO_EV_RELEASE | LUDO_EV_NEXT));
}

static void no_legal_move_passes_the_turn(void)
{
    fresh(ALL);
    CHECK_INT(ludo_roll(&g, 3, &ev), 0);
    CHECK_INT(ev.flags, LUDO_EV_ROLL | LUDO_EV_NO_MOVE | LUDO_EV_NEXT);
    CHECK_INT(ev.seat, R);
    CHECK_INT(ev.die, 3);
    CHECK_INT(g.turn, G);
    CHECK_INT(g.phase, LUDO_PH_ROLL);
    CHECK_INT(g.die, 0);
    CHECK_INT(g.turn_no, 2);
    /* A useless six passes too: there is nothing to earn the extra roll. */
    fresh(ALL);
    put(R, 52, 53, LUDO_HOME, LUDO_HOME);
    ludo_roll(&g, 6, &ev);
    CHECK(has(ev.flags, LUDO_EV_NO_MOVE | LUDO_EV_NEXT));
    CHECK_INT(g.turn, G);
    CHECK_INT(g.sixes, 0);
}

static void turns_go_clockwise_over_seated_colours(void)
{
    static const int order[] = {R, Y, B, R, Y};
    size_t i;
    fresh(1u << R | 1u << Y | 1u << B);
    for (i = 0; i < sizeof order / sizeof order[0]; i++) {
        CHECK_INT(g.turn, order[i]);
        CHECK_INT(g.turn_no, i + 1);
        ludo_roll(&g, 2, &ev);
    }
}

static void an_ordinary_move_ends_the_turn(void)
{
    fresh(ALL);
    put(R, 10, -1, -1, -1);
    CHECK_INT(play(3, 0), LUDO_EV_MOVE | LUDO_EV_NEXT);
    CHECK_INT(ev.from, 10);
    CHECK_INT(ev.to, 13);
    CHECK_INT(ev.die, 3);
    CHECK_INT(g.turn, G);
}

static void the_third_six_is_void(void)
{
    fresh(ALL);
    play(6, 0);
    CHECK_INT(g.sixes, 1);
    CHECK(has(play(6, 0), LUDO_EV_AGAIN));
    CHECK_INT(g.sixes, 2);
    CHECK_INT(ludo_roll(&g, 6, &ev), 0);
    CHECK_INT(ev.flags, LUDO_EV_ROLL | LUDO_EV_VOID | LUDO_EV_NEXT);
    CHECK_INT(ev.seat, R);
    CHECK_INT(g.turn, G);
    CHECK_INT(g.sixes, 0);
    CHECK_INT(g.pos[R][0], 6);
}

static void sixes_are_unlimited_without_the_rule(void)
{
    int i;
    fresh(ALL);
    g.rules.three_sixes = 0;
    /* More than a byte can count: the counter must not wrap to zero. */
    for (i = 0; i < 600; i++) {
        put(R, 0, -1, -1, -1);
        CHECK(has(play(6, 0), LUDO_EV_AGAIN));
        CHECK(ludo_valid(&g));
        CHECK(g.sixes > 0);
    }
    CHECK_INT(g.turn, R);
}

static void a_bonus_roll_that_is_no_six_resets_the_count(void)
{
    fresh(ALL);
    put(R, 1, 1, 1, -1);
    put(G, 1, -1, -1, -1); /* on track 14 */
    play(6, 0);
    play(6, 0);            /* red token 0 on 13 */
    CHECK_INT(g.sixes, 2);
    CHECK(has(play(1, 0), LUDO_EV_CAPTURE | LUDO_EV_AGAIN));
    CHECK_INT(g.sixes, 0);
    CHECK(has(play(6, 1), LUDO_EV_AGAIN));
    CHECK_INT(g.sixes, 1);
}

static void illegal_calls_change_nothing(void)
{
    LudoGame before;
    int i;
    static const int bad_die[] = {-1, 0, 7, 255, 262};
    fresh(ALL);
    put(R, 10, -1, 55, LUDO_HOME);
    memcpy(&before, &g, sizeof g);
    for (i = 0; i < 5; i++)
        CHECK_INT(ludo_roll(&g, bad_die[i], &ev), -1);
    for (i = -1; i <= 4; i++)
        CHECK_INT(ludo_move(&g, i, &ev), -1); /* nothing rolled yet */
    CHECK_INT(ludo_legal(&g), 0);
    CHECK(memcmp(&before, &g, sizeof g) == 0);

    ludo_roll(&g, 4, &ev);
    memcpy(&before, &g, sizeof g);
    CHECK_INT(ludo_legal(&g), 1);
    CHECK_INT(ludo_roll(&g, 4, &ev), -1);
    for (i = -1; i <= 40; i++)
        if (i != 0)
            CHECK_INT(ludo_move(&g, i, &ev), -1);
    CHECK(memcmp(&before, &g, sizeof g) == 0);
    CHECK_INT(ludo_target(&g, -1, 0, 4), ILLEGAL);
    CHECK_INT(ludo_target(&g, 4, 0, 4), ILLEGAL);
    CHECK_INT(ludo_target(&g, R, 4, 4), ILLEGAL);
    CHECK_INT(ludo_target(&g, R, 0, 7), ILLEGAL);
}

/* ---- reaching home ---------------------------------------------------- */

static void home_needs_the_exact_count(void)
{
    fresh(ALL);
    put(R, 53, 50, LUDO_HOME, -1);
    CHECK_INT(ludo_target(&g, R, 0, 2), 55);
    CHECK_INT(ludo_target(&g, R, 0, 3), LUDO_HOME);
    CHECK_INT(ludo_target(&g, R, 0, 4), ILLEGAL);
    CHECK_INT(ludo_target(&g, R, 1, 6), LUDO_HOME);
    CHECK_INT(ludo_target(&g, R, 2, 1), ILLEGAL);
}

static void home_grants_a_roll_by_house_rule(void)
{
    fresh(ALL);
    put(R, 53, -1, -1, -1);
    CHECK(has(play(3, 0), LUDO_EV_HOME | LUDO_EV_AGAIN));
    CHECK_INT(ludo_home_count(&g, R), 1);
    fresh(ALL);
    g.rules.bonus_home = 0;
    put(R, 53, -1, -1, -1);
    CHECK(has(play(3, 0), LUDO_EV_HOME | LUDO_EV_NEXT));
}

/* ---- captures --------------------------------------------------------- */

static void landing_captures_every_opponent(void)
{
    fresh(ALL);
    g.rules.blocks = 0;
    put(R, 14, -1, -1, -1);
    put(G, 3, 3, 4, -1);   /* two on track 16 */
    CHECK(has(play(2, 0), LUDO_EV_CAPTURE | LUDO_EV_AGAIN));
    CHECK_INT(ev.cap_count, 2);
    CHECK_INT(ev.cap_color[0], G);
    CHECK_INT(ev.cap_token[0], 0);
    CHECK_INT(ev.cap_token[1], 1);
    CHECK_INT(ev.cap_from[1], 3);
    CHECK_INT(g.pos[G][0], LUDO_YARD);
    CHECK_INT(g.pos[G][1], LUDO_YARD);
    CHECK_INT(g.pos[G][2], 4);
    CHECK_INT(g.has_captured[R], 1);
    CHECK_INT(g.has_captured[G], 0);
    CHECK_INT(g.stats[R].captures, 2);
    CHECK_INT(g.stats[G].losses, 2);
}

static void passing_over_does_not_capture(void)
{
    fresh(ALL);
    put(R, 14, -1, -1, -1);
    put(G, 2, -1, -1, -1);
    CHECK_INT(play(2, 0), LUDO_EV_MOVE | LUDO_EV_NEXT);
    CHECK_INT(g.pos[G][0], 2);
}

static void capture_grants_a_roll_by_house_rule(void)
{
    fresh(ALL);
    g.rules.bonus_capture = 0;
    put(R, 14, -1, -1, -1);
    put(G, 3, -1, -1, -1);
    CHECK(has(play(2, 0), LUDO_EV_CAPTURE | LUDO_EV_NEXT));
}

static void extra_rolls_do_not_stack(void)
{
    fresh(ALL);
    put(R, 10, 20, -1, -1);
    put(G, 3, -1, -1, -1);
    CHECK(has(play(6, 0), LUDO_EV_CAPTURE | LUDO_EV_AGAIN));
    CHECK(has(play(2, 1), LUDO_EV_NEXT)); /* one extra roll, not two */
    CHECK_INT(g.turn, G);
}

static void stars_protect_by_house_rule(void)
{
    fresh(ALL);
    put(R, 18, -1, -1, -1);
    put(G, 8, -1, -1, -1); /* track 21, a star */
    CHECK_INT(play(3, 0), LUDO_EV_MOVE | LUDO_EV_NEXT);
    CHECK_INT(g.pos[G][0], 8);
    fresh(ALL);
    g.rules.safe_stars = 0;
    put(R, 18, -1, -1, -1);
    put(G, 8, -1, -1, -1);
    CHECK(has(play(3, 0), LUDO_EV_CAPTURE));
}

static void start_squares_always_protect(void)
{
    fresh(ALL);
    g.rules.safe_stars = 0;
    put(R, 24, -1, -1, -1);
    put(Y, 0, -1, -1, -1);
    CHECK_INT(play(2, 0), LUDO_EV_MOVE | LUDO_EV_NEXT); /* foreign start */
    CHECK_INT(g.pos[Y][0], 0);
    fresh(ALL);
    put(B, 13, -1, -1, -1); /* on RED's start */
    CHECK(has(play(6, 0), LUDO_EV_RELEASE));
    CHECK_INT(ev.cap_count, 0);
    CHECK_INT(g.pos[B][0], 13);
}

static void columns_are_private(void)
{
    fresh(ALL);
    put(R, 51, -1, -1, -1);
    put(G, 51, -1, -1, -1);
    CHECK_INT(play(1, 0), LUDO_EV_MOVE | LUDO_EV_NEXT);
    CHECK_INT(g.pos[G][0], 51);
}

/* ---- blocks ----------------------------------------------------------- */

static void blocks_stop_opponents(void)
{
    fresh(ALL);
    put(R, 14, -1, -1, -1);
    put(G, 4, 4, -1, -1); /* pair on track 17 */
    CHECK_INT(ludo_target(&g, R, 0, 2), 16);
    CHECK_INT(ludo_target(&g, R, 0, 3), ILLEGAL); /* land */
    CHECK_INT(ludo_target(&g, R, 0, 4), ILLEGAL); /* pass */
    CHECK_INT(ludo_target(&g, G, 0, 3), 7);       /* owner walks freely */
    g.pos[G][2] = 2;
    CHECK_INT(ludo_target(&g, G, 2, 5), 7);
    CHECK_INT(ludo_target(&g, G, 2, 2), 4);
    ludo_roll(&g, 4, &ev);
    CHECK(has(ev.flags, LUDO_EV_NO_MOVE));
}

static void blocks_hold_on_safe_squares_too(void)
{
    fresh(ALL);
    put(R, 19, -1, -1, -1);
    put(G, 8, 8, -1, -1); /* pair on the star, track 21 */
    CHECK_INT(ludo_target(&g, R, 0, 2), ILLEGAL);
    CHECK_INT(ludo_target(&g, R, 0, 5), ILLEGAL);
}

static void two_colours_make_no_block(void)
{
    fresh(ALL);
    put(R, 19, -1, -1, -1);
    put(G, 8, -1, -1, -1);  /* track 21 */
    put(B, 34, -1, -1, -1); /* track 21 */
    CHECK_INT(ludo_target(&g, R, 0, 2), 21);
    CHECK_INT(ludo_target(&g, R, 0, 5), 24);
}

static void blocks_can_be_switched_off(void)
{
    fresh(ALL);
    g.rules.blocks = 0;
    put(R, 14, -1, -1, -1);
    put(G, 4, 4, -1, -1);
    CHECK_INT(ludo_target(&g, R, 0, 4), 18);
    CHECK_INT(ludo_target(&g, R, 0, 3), 17);
}

static void coming_out_ignores_a_block(void)
{
    fresh(ALL);
    put(R, -1, -1, 0, -1);
    put(B, 13, 13, -1, -1); /* pair on RED's start */
    CHECK_INT(ludo_target(&g, R, 0, 6), 0);
    CHECK(has(play(6, 0), LUDO_EV_RELEASE | LUDO_EV_AGAIN));
    CHECK_INT(g.pos[B][0], 13);
    CHECK_INT(g.pos[B][1], 13);
    CHECK(ludo_valid(&g));
    /* Tokens already sharing the square walk away from it normally. */
    CHECK_INT(ludo_target(&g, R, 0, 3), 3);
    /* GREEN, whose square this is not, may not pass the red and blue pairs. */
    put(G, 38, -1, -1, -1);
    CHECK_INT(ludo_target(&g, G, 0, 1), ILLEGAL);
}

static void blocks_do_not_reach_into_the_column(void)
{
    fresh(ALL);
    put(R, 49, -1, -1, -1);
    put(G, 38, 38, -1, -1); /* track 51: the corner RED never visits */
    CHECK_INT(ludo_target(&g, R, 0, 2), 51);
    CHECK_INT(ludo_target(&g, R, 0, 6), 55);
}

/* A seat that has finished cannot lift its block again, so it stops being one;
 * otherwise the others might never get home. */
static void finished_colours_do_not_block(void)
{
    fresh(ALL);
    g.rules.tokens_to_win = 2;
    put(G, 4, 4, LUDO_HOME, LUDO_HOME); /* pair on track 17 */
    g.rank[G] = 1;
    g.ranked = 1;
    put(R, 14, -1, -1, -1);
    CHECK(ludo_valid(&g));
    CHECK_INT(ludo_target(&g, R, 0, 4), 18);
    CHECK_INT(ludo_target(&g, G, 0, 4), ILLEGAL);
    CHECK(has(play(3, 0), LUDO_EV_CAPTURE));
    CHECK_INT(ev.cap_count, 2);
    CHECK(ludo_valid(&g));
}

/* ---- capture before entering the column -------------------------------- */

static void without_a_capture_tokens_lap(void)
{
    fresh(ALL);
    g.rules.capture_to_enter = 1;
    put(R, 48, 50, -1, -1);
    CHECK_INT(ludo_next_pos(&g, R, 50), 0);
    CHECK_INT(ludo_next_pos(&g, R, 49), 50);
    CHECK_INT(ludo_target(&g, R, 0, 2), 50);
    CHECK_INT(ludo_target(&g, R, 0, 3), 0);
    CHECK_INT(ludo_target(&g, R, 0, 5), 2);
    CHECK_INT(ludo_target(&g, R, 1, 6), 5);
    CHECK_INT(play(5, 0), LUDO_EV_MOVE | LUDO_EV_NEXT);
    CHECK_INT(ev.from, 48);
    CHECK_INT(ev.to, 2);
    CHECK_INT(g.stats[R].steps, 5);
}

static void a_capture_opens_the_column_for_the_colour(void)
{
    fresh(ALL);
    g.rules.capture_to_enter = 1;
    put(R, 48, 14, -1, -1);
    put(G, 3, -1, -1, -1);
    put(B, 48, -1, -1, -1);
    CHECK(has(play(2, 1), LUDO_EV_CAPTURE));
    CHECK_INT(ludo_next_pos(&g, R, 50), 51);
    CHECK_INT(ludo_target(&g, R, 0, 5), 53);
    CHECK_INT(ludo_target(&g, B, 0, 5), 2); /* others still lap */
}

static void a_lapping_token_can_capture(void)
{
    fresh(ALL);
    g.rules.capture_to_enter = 1;
    put(R, 48, -1, -1, -1);
    put(B, 15, -1, -1, -1); /* track 2 */
    CHECK(has(play(5, 0), LUDO_EV_CAPTURE | LUDO_EV_AGAIN));
    CHECK_INT(g.pos[R][0], 2);
}

static void blocks_stop_a_lapping_token(void)
{
    fresh(ALL);
    g.rules.capture_to_enter = 1;
    g.has_captured[B] = 1;
    put(R, 48, -1, -1, -1);
    put(B, 13, 13, -1, -1); /* on RED's start: only the yard ignores it */
    CHECK_INT(ludo_target(&g, R, 0, 3), ILLEGAL);
    CHECK_INT(ludo_target(&g, R, 0, 4), ILLEGAL);
    CHECK_INT(ludo_target(&g, R, 1, 6), 0);
}

/* BLUE's pair would shut YELLOW in for ever: its other tokens can circle the
 * board without end, so BLUE would never have to open it. */
static void lapping_colours_do_not_block(void)
{
    fresh(1u << Y | 1u << B);
    g.rules.capture_to_enter = 1;
    put(Y, 12, 12, 12, 12);
    put(B, 0, 0, 4, 6);
    CHECK_INT(ludo_target(&g, Y, 0, 1), 13);
    CHECK_INT(ludo_target(&g, Y, 0, 2), 14);
    g.has_captured[B] = 1;
    CHECK_INT(ludo_target(&g, Y, 0, 1), ILLEGAL);
}

/* ---- finishing -------------------------------------------------------- */

static void ranks_in_a_free_for_all(void)
{
    uint32_t f;
    int c;
    fresh(ALL);
    for (c = 0; c < LUDO_SEATS; c++)
        put(c, 55, LUDO_HOME, LUDO_HOME, LUDO_HOME);

    f = play(1, 0);
    CHECK(has(f, LUDO_EV_HOME | LUDO_EV_FINISHED | LUDO_EV_NEXT));
    CHECK(!(f & (LUDO_EV_AGAIN | LUDO_EV_OVER))); /* no roll to spend */
    CHECK_INT(g.rank[R], 1);
    CHECK_INT(g.turn, G);
    CHECK(ludo_valid(&g));

    ludo_roll(&g, 2, &ev); /* GREEN overshoots */
    play(1, 0);            /* YELLOW finishes  */
    CHECK_INT(g.rank[Y], 2);
    ludo_roll(&g, 2, &ev); /* BLUE overshoots  */
    CHECK_INT(g.turn, G);  /* RED is skipped   */
    CHECK(ludo_valid(&g));

    f = play(1, 0);
    CHECK(has(f, LUDO_EV_FINISHED | LUDO_EV_OVER));
    CHECK(!(f & (LUDO_EV_AGAIN | LUDO_EV_NEXT)));
    CHECK_INT(g.rank[G], 3);
    CHECK_INT(g.rank[B], 4);
    CHECK_INT(g.ranked, 4);
    CHECK_INT(g.phase, LUDO_PH_OVER);
    CHECK_INT(g.die, 0);
    CHECK(ludo_valid(&g));
    CHECK_INT(ludo_roll(&g, 1, &ev), -1);
    CHECK_INT(ludo_move(&g, 0, &ev), -1);
}

static void finishing_with_a_six_earns_nothing(void)
{
    fresh(0x7);
    put(R, 50, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    CHECK(has(play(6, 0), LUDO_EV_FINISHED | LUDO_EV_NEXT));
    CHECK_INT(g.turn, G);
    CHECK_INT(g.sixes, 0);
}

static void fewer_tokens_to_win(void)
{
    fresh(1u << R | 1u << Y);
    g.rules.tokens_to_win = 2;
    put(R, 55, LUDO_HOME, 30, -1);
    CHECK_INT(ludo_progress(&g, R), (56 + 57) * 100 / 114);
    CHECK(has(play(1, 0), LUDO_EV_FINISHED | LUDO_EV_OVER));
    CHECK_INT(g.rank[R], 1);
    CHECK_INT(g.rank[Y], 2);
    CHECK_INT(ludo_progress(&g, R), 100);
    CHECK_INT(ludo_target(&g, R, 2, 3), ILLEGAL);
    CHECK(ludo_valid(&g));
}

static void progress(void)
{
    fresh(ALL);
    CHECK_INT(ludo_progress(&g, R), 0);
    put(R, 0, -1, -1, -1);
    CHECK_INT(ludo_progress(&g, R), 0);
    put(R, 56, 56, -1, -1);
    CHECK_INT(ludo_progress(&g, R), 50);
    put(R, 56, 56, 56, 55);
    CHECK_INT(ludo_progress(&g, R), 99);
    put(R, 56, 56, 56, 56);
    CHECK_INT(ludo_progress(&g, R), 100);
}

/* ---- teams ------------------------------------------------------------ */

static void team_game(void)
{
    fresh(ALL);
    g.rules.teams = 1;
}

static void partners_do_not_fight(void)
{
    team_game();
    put(R, 27, -1, -1, -1);
    put(Y, 3, 5, 5, -1);  /* one on track 29, a pair on 31 */
    CHECK_INT(ludo_target(&g, R, 0, 6), 33);
    CHECK_INT(play(2, 0), LUDO_EV_MOVE | LUDO_EV_NEXT);
    CHECK_INT(g.pos[Y][0], 3);
    CHECK(ludo_valid(&g)); /* partners may share an unsafe square */
    /* They are two single tokens to an opponent, who takes both. */
    put(G, 14, -1, -1, -1); /* track 27 */
    CHECK(has(play(2, 0), LUDO_EV_CAPTURE));
    CHECK_INT(ev.cap_count, 2);
    CHECK_INT(g.pos[R][0], LUDO_YARD);
    CHECK_INT(g.pos[Y][0], LUDO_YARD);
}

static void opponents_still_block_in_teams(void)
{
    team_game();
    put(R, 14, -1, -1, -1);
    put(B, 30, 30, -1, -1); /* track 17 */
    CHECK_INT(ludo_target(&g, R, 0, 4), ILLEGAL);
}

static void a_done_seat_plays_for_its_partner(void)
{
    team_game();
    put(R, 55, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    put(Y, 10, -1, -1, -1);
    CHECK_INT(ludo_mover(&g), R);
    /* Not ranked yet: RED may still end up on the losing side. The bonus roll
     * stays, because there is somebody to use it for. */
    CHECK(has(play(1, 0), LUDO_EV_HOME | LUDO_EV_AGAIN));
    CHECK(!(ev.flags & (LUDO_EV_FINISHED | LUDO_EV_OVER)));
    CHECK_INT(g.rank[R], 0);
    CHECK_INT(g.turn, R);
    CHECK_INT(ludo_mover(&g), Y);
    CHECK(ludo_valid(&g));

    CHECK(has(play(4, 0), LUDO_EV_NEXT));
    CHECK_INT(ev.seat, R);
    CHECK_INT(ev.color, Y);
    CHECK_INT(g.pos[Y][0], 14);
    CHECK_INT(g.stats[R].rolls, 2);
    CHECK_INT(g.stats[Y].steps, 4);

    ludo_roll(&g, 1, &ev); /* GREEN  */
    ludo_roll(&g, 1, &ev); /* YELLOW */
    CHECK_INT(ev.color, Y);
    ludo_move(&g, 0, &ev);
    ludo_roll(&g, 1, &ev); /* BLUE   */
    CHECK_INT(g.turn, R);  /* RED stays in the order */
}

static void a_team_wins_together(void)
{
    team_game();
    put(R, LUDO_HOME, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    put(Y, 53, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    put(G, 5, -1, -1, -1);
    put(B, 40, -1, -1, -1);
    CHECK(has(play(3, 0), LUDO_EV_HOME | LUDO_EV_FINISHED | LUDO_EV_OVER));
    CHECK_INT(ev.seat, R);
    CHECK_INT(ev.color, Y);
    CHECK_INT(g.rank[R], 1); /* first of the two to be done */
    CHECK_INT(g.rank[Y], 2);
    CHECK_INT(g.rank[B], 3); /* further ahead than GREEN */
    CHECK_INT(g.rank[G], 4);
    CHECK_INT(g.ranked, 4);
    CHECK_INT(g.phase, LUDO_PH_OVER);
    CHECK(ludo_valid(&g));
}

/* GREEN is done long before anybody else, and still loses. */
static void finishing_first_is_not_winning_in_teams(void)
{
    team_game();
    put(G, LUDO_HOME, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    put(Y, LUDO_HOME, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    put(R, 55, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    CHECK(ludo_valid(&g));
    CHECK(has(play(1, 0), LUDO_EV_OVER));
    CHECK_INT(g.rank[Y], 1);
    CHECK_INT(g.rank[R], 2);
    CHECK_INT(g.rank[G], 3);
    CHECK_INT(g.rank[B], 4);
}

static void teams_honour_tokens_to_win(void)
{
    team_game();
    g.rules.tokens_to_win = 1;
    put(R, LUDO_HOME, 14, 14, -1);
    put(Y, 10, -1, -1, -1);
    CHECK_INT(ludo_mover(&g), Y);
    CHECK_INT(ludo_target(&g, R, 1, 3), ILLEGAL);
    put(G, 0, -1, -1, -1);
    CHECK_INT(ludo_target(&g, G, 0, 2), 2); /* RED's leftovers are no block */
    CHECK(ludo_valid(&g));
}

/* ---- statistics, hash, validation -------------------------------------- */

static void statistics(void)
{
    fresh(ALL);
    play(6, 0);
    play(6, 0);
    play(2, 0);
    CHECK_INT(g.stats[R].rolls, 3);
    CHECK_INT(g.stats[R].sixes, 2);
    CHECK_INT(g.stats[R].steps, 1 + 6 + 2); /* leaving the yard is one step */
}

static void hash_covers_what_matters(void)
{
    LudoGame base;
    uint32_t h;
    int c;
    fresh(ALL);
    put(R, 3, -1, -1, -1);
    memcpy(&base, &g, sizeof g);
    h = ludo_hash(&g);
    CHECK_INT(ludo_hash(&g), h);

#define DIFFERS(change)                                                    \
    do {                                                                   \
        memcpy(&g, &base, sizeof g);                                       \
        change;                                                            \
        CHECK(ludo_hash(&g) != h);                                         \
    } while (0)
    DIFFERS(g.pos[R][0] = 4);
    DIFFERS(put(R, -1, 3, -1, -1));
    DIFFERS(g.turn = G);
    DIFFERS(g.phase = LUDO_PH_MOVE);
    DIFFERS(g.die = 1);
    DIFFERS(g.sixes = 1);
    DIFFERS(g.turn_no = 2);
    DIFFERS(g.turn_no = 1u + (1u << 24));
    DIFFERS(g.ranked = 1);
    DIFFERS(g.rules.teams = 1);
    DIFFERS(g.rules.start_out = 1);
    DIFFERS(g.rules.tokens_to_win = 3);
    for (c = 0; c < LUDO_SEATS; c++) {
        DIFFERS(g.seated[c] = 0);
        DIFFERS(g.has_captured[c] = 1);
        DIFFERS(g.rank[c] = 1);
    }
#undef DIFFERS

    memcpy(&g, &base, sizeof g);
    g.stats[R].rolls = 99;
    CHECK_INT(ludo_hash(&g), h);
}

/* Peers on other machines must agree, so the value itself is part of the
 * protocol: it may only change together with the network version. */
static void hash_is_the_same_everywhere(void)
{
    fresh(ALL);
    CHECK_INT(ludo_hash(&g), UINT32_C(1323001995));
}

static void valid_rejects_corruption(void)
{
    LudoGame base;
    fresh(0x7);
    put(R, 5, -1, -1, -1);
    memcpy(&base, &g, sizeof g);
    CHECK(ludo_valid(&g));

#define REJECTS(change)                                                    \
    do {                                                                   \
        memcpy(&g, &base, sizeof g);                                       \
        change;                                                            \
        CHECK(!ludo_valid(&g));                                            \
    } while (0)
    REJECTS(g.rules.blocks = 2);
    REJECTS(g.rules.tokens_to_win = 0);
    REJECTS(g.rules.tokens_to_win = 5);
    REJECTS(g.rules.start_out = 5);
    REJECTS(g.rules.teams = 1);          /* needs four seats          */
    REJECTS(g.seated[R] = 2);
    REJECTS(g.seated[G] = g.seated[Y] = 0);
    REJECTS(g.pos[R][0] = -2);
    REJECTS(g.pos[R][0] = 57);
    REJECTS(g.pos[R][0] = 127);
    REJECTS(g.pos[B][0] = 0);            /* nobody sits there         */
    REJECTS(g.stats[B].rolls = 1);
    REJECTS(g.has_captured[B] = 1);
    REJECTS(g.has_captured[R] = 2);
    REJECTS(g.turn = B);
    REJECTS(g.turn = 200);
    REJECTS(g.phase = 3);
    REJECTS(g.turn_no = 0);
    REJECTS(g.turn_no = UINT32_MAX);     /* the next turn would wrap  */
    REJECTS(g.stats[R].rolls = UINT32_MAX);
    REJECTS(g.stats[G].steps = UINT32_MAX);
    REJECTS(g.stats[R].sixes = 1);       /* more sixes than rolls     */
    REJECTS(g.die = 3);                  /* already rolled?           */
    REJECTS(g.sixes = 3);
    REJECTS(g.phase = LUDO_PH_MOVE);     /* no die                    */
    REJECTS((g.phase = LUDO_PH_MOVE, g.die = 7));
    REJECTS((g.phase = LUDO_PH_MOVE, g.die = 6));  /* six not counted  */
    REJECTS((g.phase = LUDO_PH_MOVE, g.die = 3, g.sixes = 1));
    REJECTS((g.phase = LUDO_PH_MOVE, g.die = 3, g.turn = G)); /* stuck */
    REJECTS(g.phase = LUDO_PH_OVER);
    REJECTS(g.rank[R] = 1);
    REJECTS((g.rank[R] = 1, g.ranked = 1));        /* not done         */
    REJECTS(g.ranked = 1);
    REJECTS(g.ranked = 200);
    REJECTS(put(G, 56, 56, 56, 56));               /* done, not ranked */
    REJECTS((put(R, 56, 56, 56, 56), g.rank[R] = 1, g.ranked = 1));
    REJECTS((put(G, 56, 56, 56, 56), g.rank[G] = 2, g.ranked = 1));
    REJECTS((put(G, 56, 56, 56, 56), g.rank[G] = 5, g.ranked = 1));
    REJECTS((g.rules.tokens_to_win = 2, put(G, 56, 56, 56, -1),
             g.rank[G] = 1, g.ranked = 1));        /* one too many     */
    REJECTS(put(Y, 31, -1, -1, -1));     /* shares RED's square       */
    REJECTS((g.rules.capture_to_enter = 1, g.pos[R][0] = 52));
#undef REJECTS

    memcpy(&g, &base, sizeof g);
    g.phase = LUDO_PH_MOVE;
    g.die = 3;
    CHECK(ludo_valid(&g));
    memcpy(&g, &base, sizeof g);
    put(G, 56, 56, 56, 56);
    g.rank[G] = 1;
    g.ranked = 1;
    CHECK(ludo_valid(&g));
}

static void valid_rejects_corrupt_team_ranks(void)
{
    LudoGame base;
    team_game();
    put(R, 56, 56, 56, 56);
    CHECK(ludo_valid(&g));
    put(Y, 56, 56, 56, 56);
    CHECK(!ludo_valid(&g)); /* should be over */
    g.phase = LUDO_PH_OVER;
    g.ranked = 4;
    g.rank[R] = 2;
    g.rank[Y] = 1;
    g.rank[G] = 4;
    g.rank[B] = 3;
    CHECK(ludo_valid(&g));
    memcpy(&base, &g, sizeof g);
    g.rank[Y] = 3;
    g.rank[B] = 1; /* winners must hold 1 and 2 */
    CHECK(!ludo_valid(&g));
    memcpy(&g, &base, sizeof g);
    g.rank[R] = 1;
    CHECK(!ludo_valid(&g));
    memcpy(&g, &base, sizeof g);
    g.ranked = 3;
    CHECK(!ludo_valid(&g));
    memcpy(&g, &base, sizeof g);
    put(G, 56, 56, 56, 56);
    put(B, 56, 56, 56, 56); /* both sides cannot win */
    CHECK(!ludo_valid(&g));
}

int main(void)
{
    RUN(track_geometry);
    RUN(safe_squares_follow_the_star_rule);
    RUN(one_step_at_a_time);
    RUN(sides);
    RUN(presets);
    RUN(clamping);
    RUN(init_checks_the_seat_mask);
    RUN(init_picks_the_first_seat_clockwise);
    RUN(init_applies_and_clamps_rules);
    RUN(a_six_brings_a_token_out);
    RUN(a_one_releases_only_by_house_rule);
    RUN(no_legal_move_passes_the_turn);
    RUN(turns_go_clockwise_over_seated_colours);
    RUN(an_ordinary_move_ends_the_turn);
    RUN(the_third_six_is_void);
    RUN(sixes_are_unlimited_without_the_rule);
    RUN(a_bonus_roll_that_is_no_six_resets_the_count);
    RUN(illegal_calls_change_nothing);
    RUN(home_needs_the_exact_count);
    RUN(home_grants_a_roll_by_house_rule);
    RUN(landing_captures_every_opponent);
    RUN(passing_over_does_not_capture);
    RUN(capture_grants_a_roll_by_house_rule);
    RUN(extra_rolls_do_not_stack);
    RUN(stars_protect_by_house_rule);
    RUN(start_squares_always_protect);
    RUN(columns_are_private);
    RUN(blocks_stop_opponents);
    RUN(blocks_hold_on_safe_squares_too);
    RUN(two_colours_make_no_block);
    RUN(blocks_can_be_switched_off);
    RUN(coming_out_ignores_a_block);
    RUN(blocks_do_not_reach_into_the_column);
    RUN(finished_colours_do_not_block);
    RUN(without_a_capture_tokens_lap);
    RUN(a_capture_opens_the_column_for_the_colour);
    RUN(a_lapping_token_can_capture);
    RUN(blocks_stop_a_lapping_token);
    RUN(lapping_colours_do_not_block);
    RUN(ranks_in_a_free_for_all);
    RUN(finishing_with_a_six_earns_nothing);
    RUN(fewer_tokens_to_win);
    RUN(progress);
    RUN(partners_do_not_fight);
    RUN(opponents_still_block_in_teams);
    RUN(a_done_seat_plays_for_its_partner);
    RUN(a_team_wins_together);
    RUN(finishing_first_is_not_winning_in_teams);
    RUN(teams_honour_tokens_to_win);
    RUN(statistics);
    RUN(hash_covers_what_matters);
    RUN(hash_is_the_same_everywhere);
    RUN(valid_rejects_corruption);
    RUN(valid_rejects_corrupt_team_ranks);
    return CHECK_REPORT("engine");
}
