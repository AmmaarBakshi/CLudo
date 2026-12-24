/* store.h - settings, statistics and saved games in plat_data_dir(). */
#ifndef CLUDO_STORE_H
#define CLUDO_STORE_H

#include <stdint.h>

#include "engine.h"
#include "seat.h"

#define SAVE_SLOTS 5

typedef struct {
    char name[NAME_CAP];
    uint8_t theme;      /* index into theme_get()                          */
    uint8_t speed;      /* 0 slow, 1 normal, 2 fast, 3 instant             */
    uint8_t sound;      /* terminal bell                                   */
    uint8_t ascii;      /* plain ASCII glyphs                              */
    uint8_t auto_roll;  /* roll automatically for local players            */
    uint8_t auto_move;  /* move automatically when only one choice exists  */
    uint8_t hints;      /* show where a token would land                   */
    uint8_t turn_secs;  /* default LAN turn limit                          */
    char last_address[64];
    LudoRules rules;    /* last used rules                                 */
} Config;

typedef enum { MODE_LOCAL, MODE_BOTS, MODE_LAN, MODE_COUNT } PlayMode;

typedef struct {
    uint32_t played[MODE_COUNT], won[MODE_COUNT];
    uint32_t captures, losses, sixes, rolls, tokens_home;
    uint32_t streak, best_streak;
    uint32_t fastest_win; /* turns; 0 = none yet */
} Stats;

typedef struct {
    LudoGame game;
    Seat seat[LUDO_SEATS]; /* only SEAT_CLOSED, SEAT_LOCAL and SEAT_BOT */
    int64_t saved_at;      /* unix time */
} SaveGame;

void config_defaults(Config *c);
int config_load(Config *c); /* defaults, and -1, if it cannot be read now */
int config_save(const Config *c);

/* Zeros when there are none yet. -1 = they exist but cannot be read now, so do
 * not save over them. */
int stats_load(Stats *s);
int stats_save(const Stats *s);

/* slot 0 is the autosave; 1..SAVE_SLOTS are chosen by the player.
 * All return 0 on success. save_read rejects damaged or impossible states. */
int save_write(int slot, const SaveGame *s);
int save_read(int slot, SaveGame *s);
int save_delete(int slot);

#endif
