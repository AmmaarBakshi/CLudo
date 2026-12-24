#include <stdlib.h>

#include "check.h"
#include "../src/board.h"

static LudoRules rules;
static const BoardSize sizes[] = {BOARD_SMALL, BOARD_MEDIUM, BOARD_LARGE};

static void setup(BoardView *v, BoardSize size)
{
    int w, h;
    ludo_rules_classic(&rules);
    board_view_init(v);
    v->size = size;
    v->x = 2;
    v->y = 1;
    v->rules = &rules;
    v->now_ms = 700;
    memset(v->seated, 1, sizeof v->seated);
    board_dims(size, &w, &h);
    scr_set_ascii(0);
    scr_init(w + 5, h + 3, DEPTH_TRUE);
    scr_clear(0);
}

static void draw(const BoardView *v)
{
    scr_clear(0);
    board_draw(v, theme_get(0));
}

static void dimensions(void)
{
    int w, h;
    board_dims(BOARD_SMALL, &w, &h);
    CHECK(w == 45 && h == 15);
    board_dims(BOARD_MEDIUM, &w, &h);
    CHECK(w == 60 && h == 30);
    board_dims(BOARD_LARGE, &w, &h);
    CHECK(w == 90 && h == 45);
}

static void track_is_one_closed_path(void)
{
    uint8_t used[15][15] = {{0}};
    int i, r0, c0, r, c;
    board_square(LUDO_RED, LUDO_TRACK_LAST, 0, &r0, &c0);
    CHECK(r0 == 7 && c0 == 0);
    /* RED never visits square 51, but GREEN does as its position 38. */
    board_square(LUDO_GREEN, 38, 0, &r0, &c0);
    CHECK(r0 == 6 && c0 == 0);
    for (i = 0; i < LUDO_TRACK; i++) {
        int color = i < 26 ? LUDO_RED : LUDO_YELLOW, dr, dc;
        board_square(color, i % 26, 0, &r, &c);
        CHECK(r >= 0 && r < 15 && c >= 0 && c < 15 && !used[r][c]);
        used[r][c] = 1;
        dr = r - r0;
        dc = c - c0;
        /* Diagonal steps happen only around the four inner corners. */
        CHECK(dr * dr + dc * dc == 1 ||
              (dr * dr + dc * dc == 2 && i % 13 == 5));
        r0 = r;
        c0 = c;
    }
}

static void every_colour_shares_the_track(void)
{
    int a, b, pa, pb, r, c, r2, c2, bad = 0;
    for (a = 0; a < 4; a++)
        for (b = 0; b < 4; b++)
            for (pa = 0; pa <= LUDO_TRACK_LAST; pa++)
                for (pb = 0; pb <= LUDO_TRACK_LAST; pb++) {
                    board_square(a, pa, 0, &r, &c);
                    board_square(b, pb, 3, &r2, &c2);
                    bad += (r == r2 && c == c2) !=
                           (ludo_track_index(a, pa) ==
                            ludo_track_index(b, pb));
                }
    CHECK_INT(bad, 0);
}

static void special_squares(void)
{
    static const int start[4][2] = {{6, 1}, {1, 8}, {8, 13}, {13, 6}};
    static const int star[4][2] = {{2, 6}, {6, 12}, {12, 8}, {8, 2}};
    static const int first[4][2] = {{7, 1}, {1, 7}, {7, 13}, {13, 7}};
    static const int last[4][2] = {{7, 5}, {5, 7}, {7, 9}, {9, 7}};
    static const int home[4][2] = {{7, 6}, {6, 7}, {7, 8}, {8, 7}};
    int color, token, r, c;
    for (color = 0; color < 4; color++) {
        board_square(color, 0, 0, &r, &c);
        CHECK(r == start[color][0] && c == start[color][1]);
        board_square(color, 8, 0, &r, &c);
        CHECK(r == star[color][0] && c == star[color][1]);
        CHECK(ludo_is_star(ludo_track_index(color, 8)));
        board_square(color, LUDO_COLUMN, 0, &r, &c);
        CHECK(r == first[color][0] && c == first[color][1]);
        board_square(color, LUDO_COLUMN + 4, 0, &r, &c);
        CHECK(r == last[color][0] && c == last[color][1]);
        for (token = 0; token < 4; token++) {
            int t2, r2, c2;
            board_square(color, LUDO_HOME, token, &r, &c);
            CHECK(r == home[color][0] && c == home[color][1]);
            board_square(color, LUDO_YARD, token, &r, &c);
            CHECK((r < 6 ? 0 : 9) == (color < 2 ? 0 : 9));
            CHECK((c < 6 ? 0 : 9) == (color == 1 || color == 2 ? 9 : 0));
            for (t2 = 0; t2 < token; t2++) {
                board_square(color, LUDO_YARD, t2, &r2, &c2);
                CHECK(r != r2 || c != c2);
            }
        }
    }
}

/* Every number drawn on the board belongs to a movable token, and clicking on
 * the number picks exactly that token. */
static void numbers_match_clicks(const BoardView *v)
{
    unsigned shown = 0;
    int x, y, w, h, token, wrong = 0, unreachable = 0;

    draw(v);
    board_dims(v->size, &w, &h);
    for (y = v->y; y < v->y + h; y++)
        for (x = v->x; x < v->x + w; x++) {
            int hit = board_hit(v, x, y), digit;
            uint32_t ch = scr_at(x, y)->ch;
            if (hit >= 0 && !(v->pick_mask >> hit & 1))
                wrong++;
            if (ch < '1' || ch > '4')
                continue;
            digit = (int)ch - '1';
            shown |= 1u << digit;
            /* "1-4" stands for four tokens on one small square. */
            if (hit != digit &&
                v->pos[v->pick_color][0] != v->pos[v->pick_color][3])
                wrong++;
        }
    CHECK_INT(wrong, 0);
    for (token = 0; token < 4; token++) {
        int twin = 0, other;
        if (!(v->pick_mask >> token & 1))
            continue;
        for (other = 0; other < 4; other++)
            twin |= other != token && (shown >> other & 1) &&
                    v->pos[v->pick_color][other] ==
                    v->pos[v->pick_color][token];
        unreachable += !(shown >> token & 1) && !twin;
    }
    CHECK_INT(unreachable, 0);
}

static void clicks_find_the_tokens(void)
{
    size_t s;
    int round, color, token;
    srand(7);
    for (s = 0; s < 3; s++)
        for (round = 0; round < 150; round++) {
            BoardView v;
            setup(&v, sizes[s]);
            for (color = 0; color < 4; color++)
                for (token = 0; token < 4; token++)
                    v.pos[color][token] = (int8_t)(rand() % 12 - 1);
            v.pick_color = rand() % 4;
            for (token = 0; token < 4; token++) {
                /* The others stand apart, so no group counts are drawn. */
                for (color = 0; color < 4; color++)
                    if (color != v.pick_color)
                        v.pos[color][token] = (int8_t)(token * 9 + round % 9);
                if (round % 3 == 0)
                    v.pos[v.pick_color][token] = (int8_t)(round / 3);
                if (v.pos[v.pick_color][token] >= 0 || rand() % 2)
                    v.pick_mask |= 1u << token;
            }
            if (v.pick_mask >> (round % 4) & 1)
                v.pick_sel = round % 4;
            numbers_match_clicks(&v);
        }
}

static void clicks_elsewhere_find_nothing(void)
{
    BoardView v;
    int x, y, hits = 0;
    setup(&v, BOARD_MEDIUM);
    v.pos[LUDO_RED][0] = 3;
    for (y = -5; y < 60; y++)
        for (x = -5; x < 90; x++)
            hits += board_hit(&v, x, y) >= 0;
    CHECK_INT(hits, 0); /* nobody is choosing */
    v.pick_color = LUDO_RED;
    v.pick_mask = 1;
    for (y = -5; y < 60; y++)
        for (x = -5; x < 90; x++)
            hits += board_hit(&v, x, y) == 0;
    CHECK_INT(hits, 4 * 2); /* its own square and nothing else */
    v.moving_color = LUDO_RED;
    v.moving_token = 0;
    CHECK_INT(board_hit(&v, v.x + 4 * 4, v.y + 6 * 2), -1);
}

static int difference(Color a, Color b)
{
    return abs((int)(a >> 16) - (int)(b >> 16)) +
           abs((int)(a >> 8 & 255) - (int)(b >> 8 & 255)) +
           abs((int)(a & 255) - (int)(b & 255));
}

static int cell_changed(const Cell *a, const Cell *b)
{
    int pixels = b->ch == 0x2580 || b->ch == 0x258C || b->ch == 0x2590;
    Color was = a->ch == 0x2580 ? a->fg : a->bg;
    return difference(a->bg, b->bg) >= 60 ||
           (pixels && difference(was, b->fg) >= 60);
}

/* A token must change the look of most of any square it stands on, at any
 * size and in every theme. */
static void tokens_stand_out(void)
{
    /* Yard, start, star, both kinds of track square, column and home. */
    static const int8_t places[] = {-1, 0, 8, 9, 10, 50, 51, 52, 56};
    static Cell empty[6 * 3];
    size_t s, n;
    int color, i, x, y, hidden = 0;
    for (s = 0; s < 3; s++)
        for (i = 0; i < theme_count(); i++)
            for (color = 0; color < 4; color++)
                for (n = 0; n < sizeof places; n++) {
                    BoardView v;
                    int pos = places[n], row, col, w, h, changed = 0;
                    setup(&v, sizes[s]);
                    memset(v.seated, 0, sizeof v.seated);
                    v.seated[color] = 1;
                    memset(v.pos, pos == LUDO_HOME ? LUDO_YARD : LUDO_HOME,
                           sizeof v.pos);
                    board_square(color, pos, 0, &row, &col);
                    board_dims(v.size, &w, &h);
                    w /= 15;
                    h /= 15;
                    board_draw(&v, theme_get(i));
                    for (y = 0; y < h; y++)
                        for (x = 0; x < w; x++)
                            empty[y * w + x] = *scr_at(v.x + col * w + x,
                                                       v.y + row * h + y);
                    v.pos[color][0] = (int8_t)pos;
                    board_draw(&v, theme_get(i));
                    for (y = 0; y < h; y++)
                        for (x = 0; x < w; x++)
                            changed += cell_changed(
                                &empty[y * w + x],
                                scr_at(v.x + col * w + x, v.y + row * h + y));
                    hidden += changed * 2 < w * h;
                }
    CHECK_INT(hidden, 0);
}

static int count_glyph(uint32_t ch)
{
    int x, y, n = 0;
    for (y = 0; y < scr_height(); y++)
        for (x = 0; x < scr_width(); x++)
            n += scr_at(x, y)->ch == ch;
    return n;
}

static void rules_and_seats_change_the_board(void)
{
    BoardView v;
    setup(&v, BOARD_LARGE);
    draw(&v);
    CHECK_INT(count_glyph(0x2605), 4);
    rules.safe_stars = 0;
    draw(&v);
    CHECK_INT(count_glyph(0x2605), 0);
    v.rules = NULL;
    draw(&v);
    CHECK_INT(count_glyph(0x2605), 0);

    setup(&v, BOARD_MEDIUM);
    scr_set_ascii(1);
    draw(&v);
    CHECK_INT(count_glyph('R'), 4); /* waiting in the yard */
    CHECK_INT(count_glyph('B'), 4);
    v.seated[LUDO_BLUE] = 0;
    draw(&v);
    CHECK_INT(count_glyph('B'), 0);
    scr_set_ascii(0);
}

static void ghost_and_flash_show(void)
{
    size_t s;
    for (s = 0; s < 3; s++) {
        BoardView v;
        char *plain, *ghost, *flash;
        setup(&v, sizes[s]);
        /* Landing on an opponent must show just as well. */
        v.pos[LUDO_GREEN][0] = s == 1 ? 39 : LUDO_YARD;
        v.pick_color = LUDO_RED;
        v.pick_mask = 1;
        v.pick_sel = 0;
        draw(&v);
        plain = scr_dump(1);
        v.ghost_pos = 0;
        draw(&v);
        ghost = scr_dump(1);
        v.ghost_pos = LUDO_YARD - 1;
        v.flash_track = 20;
        draw(&v);
        flash = scr_dump(1);
        CHECK(plain && ghost && strcmp(plain, ghost) != 0);
        CHECK(plain && flash && strcmp(plain, flash) != 0);
        free(plain);
        free(ghost);
        free(flash);
    }
}

/* Off-screen positions, crowds of 16 and every depth: no crash, and nothing
 * outside the board's rectangle is touched. */
static void drawing_stays_inside(void)
{
    static const ColorDepth depths[] = {DEPTH_MONO, DEPTH_16, DEPTH_256,
                                        DEPTH_TRUE};
    size_t s;
    int mode, w, h, x, y, touched = 0;
    for (s = 0; s < 3; s++)
        for (mode = 0; mode < 8; mode++) {
            BoardView v;
            setup(&v, sizes[s]);
            scr_set_depth(depths[mode % 4]);
            scr_set_ascii(mode / 4);
            memset(v.pos, LUDO_HOME, sizeof v.pos);
            v.pos[0][0] = v.pos[1][0] = 100; /* nonsense from the caller */
            v.pick_color = LUDO_BLUE;
            v.pick_mask = 0xF;
            v.pick_sel = 3;
            v.ghost_pos = LUDO_HOME;
            v.moving_color = LUDO_GREEN;
            v.moving_token = 2;
            scr_clear(0);
            scr_fill(0, 0, scr_width(), scr_height(), RGB(1, 2, 3));
            board_draw(&v, theme_get(1));
            board_dims(v.size, &w, &h);
            for (y = 0; y < scr_height(); y++)
                for (x = 0; x < scr_width(); x++) {
                    Rect board = {v.x, v.y, w, h};
                    touched += !rect_has(board, x, y) &&
                               scr_at(x, y)->bg != RGB(1, 2, 3);
                }
            v.x = -20;
            v.y = -7;
            board_draw(&v, theme_get(1));
        }
    CHECK_INT(touched, 0);
    scr_set_ascii(0);
    scr_resize(3, 3);
    {
        BoardView v;
        board_view_init(&v); /* nobody seated, no rules */
        v.size = BOARD_LARGE;
        board_draw(&v, theme_get(0));
        CHECK_INT(board_hit(&v, 1, 1), -1);
    }
}

/* Mixed crowds larger than a square can show one by one become counts. */
static void crowds_are_counted(void)
{
    BoardView v;
    size_t s;
    int token;
    for (s = 0; s < 3; s++) {
        setup(&v, sizes[s]);
        for (token = 0; token < 4; token++) {
            v.pos[LUDO_RED][token] = 8;
            v.pos[LUDO_BLUE][token] = (int8_t)(token ? 21 : 1);
        }
        draw(&v);
        CHECK(count_glyph('4') == 1); /* four red */
        CHECK(count_glyph('3') == 1); /* and three blue on the same star */
    }
}

int main(void)
{
    RUN(dimensions);
    RUN(track_is_one_closed_path);
    RUN(every_colour_shares_the_track);
    RUN(special_squares);
    RUN(clicks_find_the_tokens);
    RUN(clicks_elsewhere_find_nothing);
    RUN(tokens_stand_out);
    RUN(rules_and_seats_change_the_board);
    RUN(ghost_and_flash_show);
    RUN(drawing_stays_inside);
    RUN(crowds_are_counted);
    scr_free();
    return CHECK_REPORT("board");
}
