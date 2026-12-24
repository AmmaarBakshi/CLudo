/* rules_ui.c - showing and editing house rules. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "app.h"

const char *const preset_name[] = {"Classic", "Quick", "Master", "Custom"};

#define ID_PRESET 100
#define ID_FIRST  101

typedef struct {
    const char *label, *help;
    size_t offset;
    uint8_t lo, hi; /* lo == 0 and hi == 1 makes a toggle */
} RuleRow;

static const RuleRow rule_rows[] = {
    {"Stars are safe", "Tokens on the four star squares cannot be captured.",
     offsetof(LudoRules, safe_stars), 0, 1},
    {"Blocks", "Two tokens of one colour on a square stop opponents.",
     offsetof(LudoRules, blocks), 0, 1},
    {"Roll again on capture", "Sending a token back earns another roll.",
     offsetof(LudoRules, bonus_capture), 0, 1},
    {"Roll again on home", "Bringing a token home earns another roll.",
     offsetof(LudoRules, bonus_home), 0, 1},
    {"Three sixes lose turn", "A third 6 in a row is void and ends the turn.",
     offsetof(LudoRules, three_sixes), 0, 1},
    {"A 1 also releases", "Leave the yard with a 1 as well as with a 6.",
     offsetof(LudoRules, release_on_one), 0, 1},
    {"Capture to go home", "Capture once before your home column opens.",
     offsetof(LudoRules, capture_to_enter), 0, 1},
    {"Teams (2 v 2)", "Red and Yellow against Green and Blue. Needs 4 players.",
     offsetof(LudoRules, teams), 0, 1},
    {"Tokens to win", "How many tokens must reach home to finish.",
     offsetof(LudoRules, tokens_to_win), 1, 4},
    {"Tokens already out", "Tokens that begin on the start square.",
     offsetof(LudoRules, start_out), 0, 4},
};
#define RULE_ROWS ((int)(sizeof rule_rows / sizeof rule_rows[0]))

static int same_rules(const LudoRules *a, const LudoRules *b)
{
    int i;
    for (i = 0; i < RULE_ROWS; i++)
        if (((const uint8_t *)a)[rule_rows[i].offset] !=
            ((const uint8_t *)b)[rule_rows[i].offset])
            return 0;
    return 1;
}

void rules_apply_preset(LudoRules *r, RulePreset p)
{
    uint8_t teams = r->teams; /* who plays with whom is not part of a preset */
    if (p == PRESET_CLASSIC)
        ludo_rules_classic(r);
    else if (p == PRESET_QUICK)
        ludo_rules_quick(r);
    else if (p == PRESET_MASTER)
        ludo_rules_master(r);
    r->teams = teams;
}

RulePreset rules_preset(const LudoRules *r)
{
    int p;
    for (p = PRESET_CLASSIC; p < PRESET_CUSTOM; p++) {
        LudoRules want = *r;
        rules_apply_preset(&want, (RulePreset)p);
        if (same_rules(r, &want))
            return (RulePreset)p;
    }
    return PRESET_CUSTOM;
}

void rules_add_rows(Form *f, const LudoRules *r)
{
    int i;
    Row *row = form_add(f, ROW_CHOICE, ID_PRESET, "Rule set",
                        "Classic, a shorter Quick game, or the harder Master.");
    snprintf(row->value, sizeof row->value, "%s", preset_name[rules_preset(r)]);
    for (i = 0; i < RULE_ROWS; i++) {
        const RuleRow *d = &rule_rows[i];
        uint8_t v = ((const uint8_t *)r)[d->offset];
        int toggle = d->lo == 0 && d->hi == 1;
        row = form_add(f, toggle ? ROW_TOGGLE : ROW_CHOICE, ID_FIRST + i,
                       d->label, d->help);
        row->on = v;
        if (!toggle)
            snprintf(row->value, sizeof row->value, "%u", (unsigned)v);
    }
}

int rules_edit(LudoRules *r, int id, int dir)
{
    const RuleRow *d;
    uint8_t *v;
    int span;

    if (id == ID_PRESET) {
        /* Custom is only a description, so cycle through the real presets. */
        int p = rules_preset(r);
        p = p == PRESET_CUSTOM ? PRESET_CLASSIC
                               : (p + dir + PRESET_CUSTOM) % PRESET_CUSTOM;
        rules_apply_preset(r, (RulePreset)p);
        return 1;
    }
    if (id < ID_FIRST || id >= ID_FIRST + RULE_ROWS)
        return 0;
    d = &rule_rows[id - ID_FIRST];
    v = (uint8_t *)r + d->offset;
    span = d->hi - d->lo + 1;
    *v = (uint8_t)(d->lo + (*v - d->lo + dir + span) % span);
    return 1;
}

void rules_summary(const LudoRules *r, char *out, int cap)
{
    snprintf(out, (size_t)cap, "%s rules%s%s%s%s, %d token%s to win",
             preset_name[rules_preset(r)], r->teams ? ", 2 v 2 teams" : "",
             r->safe_stars ? ", safe stars" : "", r->blocks ? ", blocks" : "",
             r->capture_to_enter ? ", capture to go home" : "",
             r->tokens_to_win, r->tokens_to_win == 1 ? "" : "s");
}
