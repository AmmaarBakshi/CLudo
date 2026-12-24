/* app.h - shared application state, frame loop, dialogs and pages. */
#ifndef CLUDO_APP_H
#define CLUDO_APP_H

#include <stdint.h>

#include "form.h"
#include "lan.h"
#include "match.h"
#include "screen.h"
#include "store.h"
#include "term.h"
#include "theme.h"
#include "widgets.h"

#define CLUDO_VERSION "1.0.0"
#define APP_MIN_W 80
#define APP_MIN_H 24

typedef struct {
    Config cfg;       /* what is in effect                                */
    Config file;      /* as it was loaded                                 */
    Config given;     /* after applying the command line                  */
    int cfg_locked;   /* the file could not be read: do not overwrite it  */
    Stats stats;
    const Theme *t;
    uint64_t now;     /* time of the current frame                        */
    uint64_t seed;    /* 0 = unpredictable dice                           */
    int quit;         /* set by Ctrl-C: every loop unwinds                */

    /* What lies behind dialogs. It is updated and drawn on every frame, so a
     * network game keeps running while a dialog is open. */
    void (*scene)(void *ctx);
    void *scene_ctx;

    char toast[96];
    uint64_t toast_until;
} App;

extern App app;

int app_start(void);             /* 0 ok, -1 no usable terminal            */
void app_stop(void);
void app_apply_config(void);     /* theme, ASCII mode                      */
int app_save_config(void);       /* without one-off command line options   */

/* Present the frame and wait briefly for input. 1 = key filled in. */
int app_step(Key *k);
void app_scene(void);
void app_set_scene(void (*scene)(void *), void *ctx);
void app_backdrop(void *ctx);    /* decorative default scene               */

void app_toast(const char *text);
void app_bell(void);

/* Draw the scene, darken it, and return the inside of a centred dialog. */
Rect app_dialog(const char *title, int w, int h);
int app_confirm(const char *title, const char *text, const char *yes,
                const char *no);                        /* 1 = yes         */
void app_message(const char *title, const char *text);
/* Edit buf in place. 1 = accepted and not empty. */
int app_prompt(const char *title, const char *label, char *buf, int cap);

/* pages.c */
void page_settings(void);
void page_help(void);
void page_stats(void);

/* rules_ui.c */
typedef enum { PRESET_CLASSIC, PRESET_QUICK, PRESET_MASTER, PRESET_CUSTOM }
    RulePreset;
extern const char *const preset_name[];
RulePreset rules_preset(const LudoRules *r);
void rules_apply_preset(LudoRules *r, RulePreset p);
void rules_add_rows(Form *f, const LudoRules *r); /* uses ids 100..119     */
int rules_edit(LudoRules *r, int id, int dir);    /* 1 = id was a rule row */
/* One-line description such as "Quick: stars safe, blocks, 2 tokens to win" */
void rules_summary(const LudoRules *r, char *out, int cap);

/* setup.c */
/* Edit seats and rules. lan adds open seats, room name and turn limit.
 * 1 = start, 0 = back. */
int setup_screen(Lobby *lobby, int lan);
void setup_defaults(Lobby *lobby, int lan);
const char *bot_name(int seat);
/* Step a seat through person, open, bot levels and empty. */
void setup_change_seat(Lobby *lobby, int seat, int lan, int dir);
const char *setup_seat_label(const Seat *s, int lan);
/* NULL when the game can start, else what is missing. Open seats count only
 * if with_open is set. */
const char *setup_problem(const Lobby *lobby, int with_open);

/* play.c */
typedef enum { PLAY_LEAVE, PLAY_REMATCH, PLAY_LOBBY } PlayResult;
PlayResult play_match(Match *m); /* does not free m */

/* lobby.c */
void lan_host_flow(void);
void lan_join_flow(const char *address); /* NULL = show the list of games */

#endif
