/* preview.c - prints sample screens, to judge the look without playing.
 *
 *   preview                       list the scenes
 *   preview medium                one scene in true colour
 *   preview -t Neon large         ...with another theme
 *   preview -d 16 medium          ...at 256, 16 or 0 (no) colours
 *   preview -a small              ...in ASCII
 *   preview -m 700 logo           ...at 700 ms into its animation
 *
 * Build (from the project directory):
 *   gcc -std=c11 -O2 -o build/preview tools/preview.c src/screen.c \
 *       src/theme.c src/widgets.c src/board.c src/engine.c src/text.c \
 *       src/keys.c src/term_posix.c                                       */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/board.h"
#include "../src/text.h"

static const Theme *theme;
static uint64_t now_ms = 700; /* the middle of a pulse */
static LudoRules rules;

static void canvas(int w, int h)
{
    scr_resize(w, h);
    scr_clear(theme->bg);
}

/* A mid-game position with single tokens, piles and a finished token. */
static void midgame(BoardView *v, BoardSize size, int x, int y)
{
    static const int8_t pos[LUDO_SEATS][LUDO_TOKENS] = {
        {-1, 5, 21, 53}, {-1, -1, 0, 8}, {56, 34, 34, 17}, {-1, 42, 47, 56}
    };
    board_view_init(v);
    v->size = size;
    v->x = x;
    v->y = y;
    v->rules = &rules;
    v->now_ms = now_ms;
    v->turn = LUDO_RED;
    memset(v->seated, 1, sizeof v->seated);
    memcpy(v->pos, pos, sizeof pos);
}

/* Piles of two, three and four, of one colour and mixed. */
static void crowded(BoardView *v, BoardSize size, int x, int y)
{
    static const int8_t pos[LUDO_SEATS][LUDO_TOKENS] = {
        {3, 3, 3, 3}, {48, 48, 8, 8}, {30, 30, 30, 34}, {21, 21, 56, 56}
    };
    midgame(v, size, x, y);
    memcpy(v->pos, pos, sizeof pos);
    v->turn = LUDO_GREEN;
}

static void show_board(BoardSize size, void (*setup)(BoardView *, BoardSize,
                                                     int, int))
{
    BoardView v;
    int w, h;
    board_dims(size, &w, &h);
    canvas(w + 2, h + 2);
    setup(&v, size, 1, 1);
    board_draw(&v, theme);
}

/* Red chooses between three tokens; the second is highlighted. */
static void picking(BoardView *v, BoardSize size, int x, int y)
{
    midgame(v, size, x, y);
    v->pick_color = LUDO_RED;
    v->pick_mask = 0xE;
    v->pick_sel = 1;
    v->ghost_pos = 11;
}

/* Choosing from piles, with one token on the move and a captured square. */
static void crowded_picking(BoardView *v, BoardSize size, int x, int y)
{
    crowded(v, size, x, y);
    v->pos[LUDO_GREEN][0] = LUDO_YARD;
    v->pick_color = LUDO_GREEN;
    v->pick_mask = 0xE;
    v->pick_sel = 2;
    v->ghost_pos = 13;
    v->moving_color = LUDO_BLUE;
    v->moving_token = 0;
    v->pos[LUDO_BLUE][0] = 28;
    v->flash_track = 46;
}

/* Rolled a six: green may bring out a token, blue's is just leaving. */
static void leaving_yard(BoardView *v, BoardSize size, int x, int y)
{
    midgame(v, size, x, y);
    v->turn = v->pick_color = LUDO_GREEN;
    v->pick_mask = 0xF;
    v->pick_sel = 1;
    v->ghost_pos = 0; /* where another green token already stands */
    v->moving_color = LUDO_BLUE;
    v->moving_token = 0;
}

static void two_seats(BoardView *v, BoardSize size, int x, int y)
{
    midgame(v, size, x, y);
    v->seated[LUDO_GREEN] = v->seated[LUDO_BLUE] = 0;
    v->turn = LUDO_YELLOW;
}

static void scene_small(void) { show_board(BOARD_SMALL, midgame); }
static void scene_small_pick(void) { show_board(BOARD_SMALL, picking); }
static void scene_small_yard(void) { show_board(BOARD_SMALL, leaving_yard); }
static void scene_small_crowd(void) { show_board(BOARD_SMALL, crowded); }
static void scene_small_crowd_pick(void)
{
    show_board(BOARD_SMALL, crowded_picking);
}
static void scene_medium(void) { show_board(BOARD_MEDIUM, midgame); }
static void scene_medium_pick(void) { show_board(BOARD_MEDIUM, picking); }
static void scene_medium_yard(void)
{
    show_board(BOARD_MEDIUM, leaving_yard);
}
static void scene_medium_crowd(void) { show_board(BOARD_MEDIUM, crowded); }
static void scene_medium_crowd_pick(void)
{
    show_board(BOARD_MEDIUM, crowded_picking);
}
static void scene_medium_two(void) { show_board(BOARD_MEDIUM, two_seats); }
static void scene_large(void) { show_board(BOARD_LARGE, midgame); }
static void scene_large_pick(void) { show_board(BOARD_LARGE, picking); }
static void scene_large_yard(void) { show_board(BOARD_LARGE, leaving_yard); }
static void scene_large_crowd(void) { show_board(BOARD_LARGE, crowded); }
static void scene_large_crowd_pick(void)
{
    show_board(BOARD_LARGE, crowded_picking);
}

static void scene_dice(void)
{
    int i;
    canvas(80, 24);
    for (i = 0; i < 7; i++) {
        ui_die(theme, 2 + i * 11, 1, i, 1, theme->die_face);
        ui_die(theme, 4 + i * 11, 19, i, 0, theme->die_face);
        if (i < 4) {
            ui_die(theme, 2 + i * 11, 7, i + 3, 1, theme->seat[i]);
            ui_die(theme, 2 + i * 11, 13, i + 3, 1,
                   col_mix(theme->die_face, theme->seat[i], 25));
            ui_die(theme, 48 + i * 7, 8, i + 3, 0, theme->seat[i]);
        }
    }
}

static void scene_logo(void)
{
    Rect big = {0, 1, 80, 9}, mid = {0, 11, 50, 6}, line = {50, 13, 30, 1};
    canvas(80, 18);
    ui_logo(theme, big, now_ms);
    ui_logo(theme, mid, now_ms);
    ui_logo(theme, line, now_ms);
}

static void sample_box(Rect r)
{
    static const char *const items[] = {
        "Play on this computer", "Host a game on this network",
        "Join a game", "Statistics"
    };
    Rect in = {r.x + 2, r.y + 1, r.w - 4, r.h - 2};
    TextField f;
    int i, x;

    ui_shadow(theme, r);
    ui_box(theme, r, "New game", theme->edge);
    for (i = 0; i < 4; i++) {
        Color bg = i == 1 ? theme->sel_bg : theme->panel;
        scr_fill(in.x, in.y + 1 + i, in.w, 1, bg);
        scr_text(in.x + 1, in.y + 1 + i, i == 1 ? theme->sel_fg : theme->text,
                 bg, i == 1 ? ATTR_BOLD : 0, items[i]);
    }
    ui_rule(theme, in.x, in.y + 6, in.w);
    for (i = 0; i < 4; i++) {
        scr_text(in.x + 1, in.y + 7 + i, theme->seat[i], theme->panel, 0,
                 "\xE2\x97\x8F");
        scr_text(in.x + 3, in.y + 7 + i, theme->seat_light[i], theme->panel,
                 ATTR_BOLD, ludo_color_name[i]);
        ui_bar(in.x + 11, in.y + 7 + i, 20, 13 + i * 27, theme->seat[i],
               theme->board);
    }
    ui_right(in.x + in.w - 1, in.y + 7, theme->good, theme->panel, 0, "good");
    ui_right(in.x + in.w - 1, in.y + 8, theme->warn, theme->panel, 0, "warn");
    ui_right(in.x + in.w - 1, in.y + 9, theme->bad, theme->panel, 0, "bad");
    field_init(&f, 24, "Ren\xC3\xA9" "e");
    field_draw(theme, &f, in.x + 1, in.y + 12, 18, 1, 100);
    field_init(&f, 60, "a text that is longer than its field");
    field_draw(theme, &f, in.x + 21, in.y + 12, 18, 0, 0);
    ui_wrap(in.x + 1, in.y + 14, in.w - 2, 2, theme->dim, theme->panel, 0,
            "Everyone on the same Wi-Fi can join. The first to bring all "
            "four tokens home wins, and the others play on for the places.");
    x = ui_key(theme, in.x + 1, in.y + 17, "Enter", "start");
    ui_key(theme, x, in.y + 17, "Esc", "back");
}

static void scene_widgets(void)
{
    Rect r = {4, 1, 50, 20}, over = {36, 13, 26, 5};
    canvas(66, 23);
    sample_box(r);
    ui_shadow(theme, over);
    ui_box(theme, over, NULL, theme->accent);
    ui_center(over, over.y + 2, theme->text, theme->panel, 0,
              "Leave this game?");
}

static void scene_confetti(void)
{
    Rect all = {0, 0, 80, 24}, box = rect_center(40, 7);
    canvas(80, 24);
    box.x = 20;
    box.y = 8;
    ui_confetti(theme, all, now_ms);
    ui_shadow(theme, box);
    ui_box(theme, box, "Result", theme->accent);
    ui_center(box, 11, theme->accent, theme->panel, ATTR_BOLD, "Red wins!");
}

/* The board as it appears in the game: beside a panel. */
static void scene_game(void)
{
    BoardView v;
    Rect r = {64, 1, 50, 20};
    canvas(118, 32);
    midgame(&v, BOARD_MEDIUM, 1, 1);
    board_draw(&v, theme);
    sample_box(r);
    ui_die(theme, 64, 24, 5, 1, theme->die_face);
}

static const struct { const char *name; void (*draw)(void); } scenes[] = {
    {"small", scene_small},
    {"small-pick", scene_small_pick},
    {"small-yard", scene_small_yard},
    {"small-crowd", scene_small_crowd},
    {"small-crowd-pick", scene_small_crowd_pick},
    {"medium", scene_medium},
    {"medium-pick", scene_medium_pick},
    {"medium-yard", scene_medium_yard},
    {"medium-crowd", scene_medium_crowd},
    {"medium-crowd-pick", scene_medium_crowd_pick},
    {"medium-two", scene_medium_two},
    {"large", scene_large},
    {"large-pick", scene_large_pick},
    {"large-yard", scene_large_yard},
    {"large-crowd", scene_large_crowd},
    {"large-crowd-pick", scene_large_crowd_pick},
    {"dice", scene_dice},
    {"logo", scene_logo},
    {"widgets", scene_widgets},
    {"confetti", scene_confetti},
    {"game", scene_game}
};

static int usage(void)
{
    size_t i;
    printf("usage: preview [-t theme] [-d 256|16|0] [-a] [-m ms] scene\n"
           "scenes:");
    for (i = 0; i < sizeof scenes / sizeof scenes[0]; i++)
        printf(" %s", scenes[i].name);
    printf("\nthemes:");
    for (i = 0; i < (size_t)theme_count(); i++)
        printf(" %s", theme_get((int)i)->name);
    printf("\n");
    return 1;
}

static int find_theme(const char *name)
{
    int i;
    for (i = 0; i < theme_count(); i++)
        if (strcmp(theme_get(i)->name, name) == 0)
            theme = theme_get(i);
    return strcmp(theme->name, name) == 0;
}

static void print_scene(void (*draw)(void), ColorDepth depth)
{
    char *text;
    scr_set_depth(depth);
    draw();
    if (depth != DEPTH_TRUE) { /* a dump is always true colour */
        scr_present();
        return;
    }
    text = scr_dump(1);
    if (text)
        fputs(text, stdout);
    free(text);
}

int main(int argc, char **argv)
{
    ColorDepth depth = DEPTH_TRUE;
    size_t s;
    int i;

    theme = theme_get(0);
    ludo_rules_classic(&rules);
    scr_init(1, 1, DEPTH_TRUE);
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        const char *value = i + 1 < argc ? argv[i + 1] : "";
        switch (argv[i][1]) {
        case 'a':
            scr_set_ascii(1);
            continue;
        case 't':
            if (!find_theme(value))
                return usage();
            break;
        case 'd':
            depth = strcmp(value, "256") == 0 ? DEPTH_256
                  : strcmp(value, "16") == 0 ? DEPTH_16 : DEPTH_MONO;
            break;
        case 'm':
            now_ms = strtoull(value, NULL, 10);
            break;
        default:
            return usage();
        }
        i++;
    }
    for (s = 0; i < argc && s < sizeof scenes / sizeof scenes[0]; s++)
        if (strcmp(argv[i], scenes[s].name) == 0) {
            print_scene(scenes[s].draw, depth);
            scr_free();
            return 0;
        }
    scr_free();
    return usage();
}
