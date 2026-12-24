#include "check.h"
#include "../src/ai.h"

#define ALL 0xFu
#define R   LUDO_RED
#define G   LUDO_GREEN
#define Y   LUDO_YELLOW
#define B   LUDO_BLUE

static LudoGame g;
static Rng rng;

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

static void roll(int die)
{
    LudoEvent ev;
    CHECK_INT(ludo_roll(&g, die, &ev), 0);
}

/* The hint for the current position, with its reason in `why`. */
static char why[48];
static int hint(int die)
{
    roll(die);
    return ai_hint(&g, why, sizeof why);
}

/* ---- contract ---------------------------------------------------------- */

static void nothing_to_choose(void)
{
    int level;
    fresh(ALL);
    for (level = 0; level < AI_LEVELS; level++)
        CHECK_INT(ai_choose(&g, (AiLevel)level, &rng), -1);
    CHECK_INT(ai_hint(&g, why, sizeof why), -1);
    CHECK_STR(why, "");
}

static void hint_respects_its_buffer(void)
{
    char tiny[4] = "zzz";
    fresh(ALL);
    roll(6);
    CHECK(ai_hint(&g, tiny, 0) >= 0);
    CHECK_STR(tiny, "zzz");
    CHECK(ai_hint(&g, tiny, 3) >= 0);
    CHECK_STR(tiny, "le");
}

/* Whole games under random rules: every level must always answer with a legal
 * token, leave the state alone, and between them reach the end. */
static void choices_are_legal_under_all_rules(void)
{
    int n;
    rng_seed(&rng, 5);
    for (n = 0; n < 40; n++) {
        LudoRules r;
        LudoEvent ev;
        uint8_t *field = (uint8_t *)&r;
        size_t i;
        int actions = 0, bad = 0;
        for (i = 0; i < sizeof r; i++)
            field[i] = (uint8_t)rng_below(&rng, 2);
        r.tokens_to_win = (uint8_t)(1 + rng_below(&rng, 4));
        r.start_out = (uint8_t)rng_below(&rng, 5);
        ludo_init(&g, &r, n % 3 ? ALL : 0xA, n % 4);
        while (g.phase != LUDO_PH_OVER && ++actions < 10000 && !bad) {
            LudoGame before;
            int token, level = (g.turn + n) % AI_LEVELS;
            if (g.phase == LUDO_PH_ROLL) {
                ludo_roll(&g, rng_die(&rng), &ev);
                continue;
            }
            memcpy(&before, &g, sizeof g);
            token = ai_choose(&g, (AiLevel)level, &rng);
            bad = token < 0 || token > 3 || !(ludo_legal(&g) >> token & 1u) ||
                  memcmp(&before, &g, sizeof g) != 0;
            if (!bad && level == AI_HARD)
                bad = ai_hint(&g, why, sizeof why) != token || !why[0];
            CHECK(!bad);
            ludo_move(&g, token, &ev);
        }
        CHECK_INT(g.phase, LUDO_PH_OVER);
    }
}

static void easy_tries_everything(void)
{
    int i, seen = 0;
    fresh(ALL);
    put(R, 3, 10, 17, 30);
    roll(2);
    for (i = 0; i < 200; i++)
        seen |= 1 << ai_choose(&g, AI_EASY, &rng);
    CHECK_INT(seen, 0xF);
}

/* ---- tactics and reasons ----------------------------------------------- */

static void captures(void)
{
    int level;
    fresh(ALL);
    put(R, 14, 30, -1, -1);
    put(G, 3, -1, -1, -1);
    CHECK_INT(hint(2), 0);
    CHECK_STR(why, "captures Green");
    for (level = AI_MEDIUM; level < AI_LEVELS; level++)
        CHECK_INT(ai_choose(&g, (AiLevel)level, &rng), 0);

    fresh(ALL);
    g.rules.blocks = 0;
    put(R, 14, 30, -1, -1);
    put(G, 3, 3, -1, -1);
    CHECK_INT(hint(2), 0);
    CHECK_STR(why, "captures 2 tokens");
}

static void prefers_the_dearer_victim(void)
{
    fresh(ALL);
    put(R, 1, 27, -1, -1);
    put(B, 16, -1, -1, -1); /* track 3: has walked 16  */
    put(Y, 3, -1, -1, -1);  /* track 29: has walked 3  */
    CHECK_INT(hint(2), 0);
    CHECK_STR(why, "captures Blue");
}

static void gets_home(void)
{
    fresh(1u << R | 1u << Y);
    put(R, 54, LUDO_HOME, LUDO_HOME, LUDO_HOME);
    CHECK_INT(hint(2), 0);
    CHECK_STR(why, "gets home");
    /* Winning at once beats anything else. */
    fresh(1u << R | 1u << Y);
    g.rules.tokens_to_win = 1;
    put(R, 54, 14, -1, -1);
    put(Y, 42, -1, -1, -1); /* track 16 */
    CHECK_INT(hint(2), 0);
    CHECK_STR(why, "gets home");
}

static void leaves_the_yard(void)
{
    int t;
    fresh(ALL);
    put(R, 20, -1, -1, -1);
    t = hint(6);
    CHECK(t >= 1);
    CHECK_STR(why, "leaves the yard");
}

static void escapes_danger(void)
{
    fresh(1u << R | 1u << G);
    put(R, 30, 17, -1, -1);
    put(G, 14, -1, -1, -1); /* track 27, three behind the red token on 30 */
    CHECK_INT(hint(4), 0);  /* to the star on 34 */
    CHECK_STR(why, "escapes danger");
}

static void reaches_a_star(void)
{
    fresh(1u << R | 1u << Y);
    put(R, 4, 14, -1, -1);
    CHECK_INT(hint(4), 0);
    CHECK_STR(why, "reaches a star");
}

static void only_move(void)
{
    fresh(1u << R | 1u << Y);
    put(R, 14, -1, -1, -1);
    CHECK_INT(hint(2), 0);
    CHECK_STR(why, "is the only one that can move");
}

/* RED may march past its partner's token but never "captures" it. */
static void partners_are_not_prey(void)
{
    fresh(ALL);
    g.rules.teams = 1;
    put(R, 27, -1, -1, -1);
    put(Y, 3, -1, -1, -1); /* track 29 */
    CHECK_INT(hint(1), 0);
    CHECK_STR(why, "is the only one that can move");
}

/* ---- strength ---------------------------------------------------------- */

/* Share of games in percent that `a` wins against `b`, one against one, on
 * opposite corners, with colours and first turn both alternating. */
static double win_rate(AiLevel a, AiLevel b, const LudoRules *r, int games)
{
    int n, wins = 0;
    LudoEvent ev;
    rng_seed(&rng, 1234);
    for (n = 0; n < games; n++) {
        int seat_a = n & 1 ? R : Y;
        ludo_init(&g, r, 1u << R | 1u << Y, n & 2 ? R : Y);
        while (g.phase != LUDO_PH_OVER) {
            if (g.phase == LUDO_PH_ROLL)
                ludo_roll(&g, rng_die(&rng), &ev);
            else
                ludo_move(&g, ai_choose(&g, g.turn == seat_a ? a : b, &rng),
                          &ev);
        }
        wins += g.rank[seat_a] == 1;
    }
    printf("       %s beats %s in %.1f%% of %d games\n", ai_level_name[a],
           ai_level_name[b], 100.0 * wins / games, games);
    return 100.0 * wins / games;
}

/* Every limit is at least three standard deviations above an even match, and
 * the rates measured over many more games lie well above it: 87%, 62%, 75%. */
static void levels_differ_in_strength(void)
{
    LudoRules r;
    ludo_rules_classic(&r);
    CHECK(win_rate(AI_MEDIUM, AI_EASY, &r, 500) > 78.0);
    CHECK(win_rate(AI_HARD, AI_MEDIUM, &r, 600) > 56.2);
    ludo_rules_master(&r);
    CHECK(win_rate(AI_HARD, AI_MEDIUM, &r, 200) > 62.0);
}

/* With two tokens to spare a colour can hold a block for most of the game. An
 * evaluation blind to that once lost seven quick games out of ten. */
static void hard_copes_with_lasting_blocks(void)
{
    LudoRules r;
    ludo_rules_quick(&r);
    CHECK(win_rate(AI_HARD, AI_MEDIUM, &r, 300) > 50.0);
}

int main(void)
{
    rng_seed(&rng, 1);
    RUN(nothing_to_choose);
    RUN(hint_respects_its_buffer);
    RUN(choices_are_legal_under_all_rules);
    RUN(easy_tries_everything);
    RUN(captures);
    RUN(prefers_the_dearer_victim);
    RUN(gets_home);
    RUN(leaves_the_yard);
    RUN(escapes_danger);
    RUN(reaches_a_star);
    RUN(only_move);
    RUN(partners_are_not_prey);
    RUN(levels_differ_in_strength);
    RUN(hard_copes_with_lasting_blocks);
    return CHECK_REPORT("ai");
}
