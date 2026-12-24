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

int ludo_next_pos(const LudoGame *g, int color, int pos)
{
    if (pos == LUDO_TRACK_LAST && g->rules.capture_to_enter &&
        !g->has_captured[color])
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
