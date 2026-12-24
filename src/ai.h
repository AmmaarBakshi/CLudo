/* ai.h - computer players. */
#ifndef CLUDO_AI_H
#define CLUDO_AI_H

#include "engine.h"
#include "rng.h"

typedef enum {
    AI_EASY,   /* mostly random                                    */
    AI_MEDIUM, /* sensible heuristics                              */
    AI_HARD,   /* weighs risk, reach and tempo with a look-ahead   */
    AI_LEVELS
} AiLevel;

extern const char *const ai_level_name[AI_LEVELS]; /* "Easy", ... */

/* Choose a legal token in LUDO_PH_MOVE. Returns 0..3, or -1 if none. */
int ai_choose(const LudoGame *g, AiLevel level, Rng *rng);

/* Like ai_choose at AI_HARD but deterministic; also writes a short reason
 * such as "captures Green" or "reaches a safe square" for the hint key. */
int ai_hint(const LudoGame *g, char *why, int cap);

#endif
