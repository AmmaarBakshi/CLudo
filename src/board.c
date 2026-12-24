/* board.c - the Ludo board: geometry, drawing and mouse hit-testing.
 *
 * The board is painted on a small canvas of "pixels", two per terminal cell
 * (upper and lower half block), with anti-aliased shapes. Numbers, stars and
 * other glyphs are laid over it. Terminals without colour or block glyphs get
 * a text version of the same layout instead. */
#include <string.h>

#include "board.h"

/* Provided by screen.c: what the terminal can show. */
ColorDepth scr_depth(void);
int scr_ascii(void);

#define GRID 15
#define MAX_W 90 /* cells of the largest board */
#define MAX_H 45

#define WHITE RGB(255, 255, 255)
#define BLACK RGB(0, 0, 0)

static const int cell_w[] = {3, 4, 6};
static const int cell_h[] = {1, 2, 3};

/* ---- geometry ---------------------------------------------------------- */

static const uint8_t track[LUDO_TRACK][2] = { /* row, column */
    {6, 1},   {6, 2},   {6, 3},   {6, 4},   {6, 5},   {5, 6},   {4, 6},
    {3, 6},   {2, 6},   {1, 6},   {0, 6},   {0, 7},   {0, 8},
    {1, 8},   {2, 8},   {3, 8},   {4, 8},   {5, 8},   {6, 9},   {6, 10},
    {6, 11},  {6, 12},  {6, 13},  {6, 14},  {7, 14},  {8, 14},
    {8, 13},  {8, 12},  {8, 11},  {8, 10},  {8, 9},   {9, 8},   {10, 8},
    {11, 8},  {12, 8},  {13, 8},  {14, 8},  {14, 7},  {14, 6},
    {13, 6},  {12, 6},  {11, 6},  {10, 6},  {9, 6},   {8, 5},   {8, 4},
    {8, 3},   {8, 2},   {8, 1},   {8, 0},   {7, 0},   {6, 0}
};

/* Per colour: first home column square and the step towards the centre. */
static const struct { int row, col, drow, dcol; } column[LUDO_SEATS] = {
    {7, 1, 0, 1}, {1, 7, 1, 0}, {7, 13, 0, -1}, {13, 7, -1, 0}
};

static const int yard_row[LUDO_SEATS] = {0, 0, 9, 9};
static const int yard_col[LUDO_SEATS] = {0, 9, 9, 0};

void board_dims(BoardSize size, int *w, int *h)
{
    *w = GRID * cell_w[size];
    *h = GRID * cell_h[size];
}

void board_square(int color, int pos, int token, int *row, int *col)
{
    int index = ludo_track_index(color, pos);

    if (pos < 0) {
        *row = yard_row[color] + (token / 2 ? 4 : 1);
        *col = yard_col[color] + (token % 2 ? 4 : 1);
    } else if (index >= 0) {
        *row = track[index][0];
        *col = track[index][1];
    } else { /* the column runs on into the centre, where home is */
        int step = pos > LUDO_HOME ? LUDO_HOME - LUDO_COLUMN
                                   : pos - LUDO_COLUMN;
        *row = column[color].row + step * column[color].drow;
        *col = column[color].col + step * column[color].dcol;
    }
}

void board_view_init(BoardView *v)
{
    memset(v, 0, sizeof *v);
    memset(v->pos, LUDO_YARD, sizeof v->pos);
    v->turn = -1;
    v->pick_color = -1;
    v->pick_sel = -1;
    v->ghost_pos = LUDO_YARD - 1;
    v->moving_color = v->moving_token = -1;
    v->flash_track = -1;
}

/* ---- piles: what stands on one square ---------------------------------- */

/* One drawn piece. In a crowd, tokens of one colour share a piece. */
typedef struct {
    int color;
    int count;
    unsigned tokens; /* bit set */
} Piece;

typedef struct {
    Piece piece[LUDO_SEATS * LUDO_TOKENS];
    int n;
} Pile;

static int is_moving(const BoardView *v, int color, int token)
{
    return v->moving_color == color && v->moving_token == token;
}

static void group_by_color(Pile *p)
{
    int i, n = 0;
    for (i = 0; i < p->n; i++) {
        if (n && p->piece[n - 1].color == p->piece[i].color) {
            p->piece[n - 1].count++;
            p->piece[n - 1].tokens |= p->piece[i].tokens;
        } else {
            p->piece[n++] = p->piece[i];
        }
    }
    p->n = n;
}

/* Everything on a square except the token being moved, which is drawn on top
 * later so that the others do not shuffle around while it passes. */
static void find_pile(const BoardView *v, int row, int col, Pile *p)
{
    int color, token, r, c;

    p->n = 0;
    for (color = 0; color < LUDO_SEATS; color++)
        for (token = 0; v->seated[color] && token < LUDO_TOKENS; token++) {
            Piece *q = &p->piece[p->n];
            if (is_moving(v, color, token))
                continue;
            board_square(color, v->pos[color][token], token, &r, &c);
            if (r != row || c != col)
                continue;
            q->color = color;
            q->count = 1;
            q->tokens = 1u << token;
            p->n++;
        }
    if (p->n > (v->size == BOARD_SMALL ? 3 : 4))
        group_by_color(p);
}

/* The cell, relative to the square, where piece i of n has its label. */
static void piece_cell(BoardSize size, int n, int i, int *x, int *y)
{
    static const int8_t small[4][4] = {{1}, {0, 2}, {0, 1, 2}, {0, 1, 2, 2}};
    if (size == BOARD_SMALL) {
        *x = small[n - 1][i];
        *y = 0;
    } else if (size == BOARD_MEDIUM) {
        *x = n == 1 ? 1 : i % 2 ? 3 : 0;
        *y = n == 1 ? 0 : i / 2;
    } else {
        *x = n == 1 || (n == 3 && i == 2) ? 2 : i % 2 ? 4 : 1;
        *y = n <= 2 ? 1 : i / 2 * 2;
    }
}

int board_hit(const BoardView *v, int x, int y)
{
    int cw = cell_w[v->size], ch = cell_h[v->size];
    int i, row, col, best = -1, best_d = 0;
    unsigned mask;
    Pile p;

    x -= v->x;
    y -= v->y;
    if (v->pick_color < 0 || x < 0 || y < 0 || x >= GRID * cw ||
        y >= GRID * ch)
        return -1;
    row = y / ch;
    col = x / cw;
    find_pile(v, row, col, &p);
    for (i = 0; i < p.n; i++) {
        int px, py, d, token = 0;
        mask = p.piece[i].tokens & v->pick_mask;
        if (p.piece[i].color != v->pick_color || !mask)
            continue;
        piece_cell(v->size, p.n, i, &px, &py);
        px -= x % cw;
        py -= y % ch;
        d = px * px + py * py * 4; /* cells are twice as tall as wide */
        while (!(mask >> token & 1))
            token++;
        if (v->pick_sel >= 0 && (mask >> v->pick_sel & 1))
            token = v->pick_sel;
        if (best < 0 || d < best_d) {
            best = token;
            best_d = d;
        }
    }
    return best;
}

/* ---- canvas ------------------------------------------------------------ */

typedef struct {
    uint32_t ch; /* 0 = none */
    Color fg;
    uint8_t attr;
} Glyph;

static struct {
    Color px[MAX_H * 2][MAX_W];
    Glyph glyph[MAX_H][MAX_W];
    int w, h;     /* in cells                                        */
    int cw, ch;   /* size of one board square, in cells              */
    int smooth;   /* enough colours to blend edges                   */
    int plain;    /* text shapes only: ASCII or no colour            */
    int mono;
    int beat;     /* 0..100, slow pulse shared by everything glowing */
} cv;

static void blend(int x, int y, Color c, int percent)
{
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h * 2)
        return;
    if (!cv.smooth)
        percent = percent >= 50 ? 100 : 0;
    cv.px[y][x] = col_mix(cv.px[y][x], c, percent);
}

static void set_glyph(int x, int y, uint32_t ch, Color fg, uint8_t attr)
{
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h)
        return;
    cv.glyph[y][x].ch = ch;
    cv.glyph[y][x].fg = fg;
    cv.glyph[y][x].attr = attr;
}

/* Solid cells, wiping any glyph on them. */
static void plate(int x, int y, int w, int h, Color c)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) {
            if (i < 0 || j < 0 || i >= cv.w || j >= cv.h)
                continue;
            cv.px[j * 2][i] = cv.px[j * 2 + 1][i] = c;
            cv.glyph[j][i].ch = 0;
        }
}

/* How much of a rounded rectangle covers the pixel, in percent. */
static int round_rect_cover(int px, int py, double x, double y, double w,
                            double h, double r)
{
    int i, j, hits = 0;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double u = px + (i + 0.5) / 4 - x, v = py + (j + 0.5) / 4 - y;
            double dx = u < r ? r - u : u > w - r ? u - (w - r) : 0;
            double dy = v < r ? r - v : v > h - r ? v - (h - r) : 0;
            hits += u >= 0 && v >= 0 && u <= w && v <= h &&
                    dx * dx + dy * dy <= r * r;
        }
    return hits * 100 / 16;
}

static void round_rect(double x, double y, double w, double h, double r,
                       Color c, int percent)
{
    int i, j;
    for (j = (int)y; j <= (int)(y + h); j++)
        for (i = (int)x; i <= (int)(x + w); i++)
            blend(i, j, c,
                  round_rect_cover(i, j, x, y, w, h, r) * percent / 100);
}

static void disc(double cx, double cy, double r, Color c, int percent)
{
    round_rect(cx - r, cy - r, 2 * r, 2 * r, r, c, percent);
}

static void flush(int x, int y)
{
    int i, j;
    for (j = 0; j < cv.h; j++)
        for (i = 0; i < cv.w; i++) {
            Color top = cv.px[j * 2][i], bottom = cv.px[j * 2 + 1][i];
            const Glyph *g = &cv.glyph[j][i];
            if (g->ch)
                scr_put(x + i, y + j, g->ch, g->fg, col_mix(top, bottom, 50),
                        g->attr);
            else if (top == bottom)
                scr_put(x + i, y + j, ' ', top, top, 0);
            else
                scr_put(x + i, y + j, 0x2580, top, bottom, 0);
        }
}

/* A smooth 0..100..0 pulse. */
static int pulse(uint64_t now_ms, int period)
{
    int t = (int)(now_ms % (uint64_t)period) * 200 / period;
    t = t > 100 ? 200 - t : t;
    return t * t * (300 - 2 * t) / 10000;
}

/* ---- scenery ----------------------------------------------------------- */

static Color seat_color(const BoardView *v, const Theme *t, int color)
{
    return v->seated[color] ? t->seat[color]
                            : col_mix(t->seat[color], t->board, 72);
}

static Color seat_tint(const BoardView *v, const Theme *t, int color)
{
    return v->seated[color] ? t->seat_dark[color]
                            : col_mix(t->seat_dark[color], t->board, 65);
}

/* A square of the track or of a home column. */
static void tile(const Theme *t, int row, int col, Color c)
{
    int x = col * cv.cw, y = row * cv.ch;
    plate(x, y, cv.cw, cv.ch, cv.mono ? t->bg : c);
    if (cv.mono) { /* only an outline can show where the squares are */
        int i, x1 = x + cv.cw - 1, y1 = y + cv.ch - 1;
        for (i = y; i <= y1; i++) {
            set_glyph(x, i, '[', t->text, ATTR_DIM);
            set_glyph(x1, i, ']', t->text, ATTR_DIM);
        }
        for (i = x + 1; i < x1 && cv.ch > 1; i++)
            set_glyph(i, y1, '_', t->text, ATTR_DIM);
    } else if (cv.ch == 3 && cv.smooth) { /* soften the corners */
        blend(x, y * 2, t->board, 45);
        blend(x + 5, y * 2, t->board, 45);
        blend(x, y * 2 + 5, t->board, 45);
        blend(x + 5, y * 2 + 5, t->board, 45);
    }
}

/* Cell for a glyph that marks a whole square. */
static void mark(int row, int col, uint32_t ch, Color fg)
{
    int x, y;
    piece_cell(cv.ch == 1 ? BOARD_SMALL : cv.ch == 2 ? BOARD_MEDIUM
                                                     : BOARD_LARGE,
               1, 0, &x, &y);
    set_glyph(col * cv.cw + x, row * cv.ch + y, ch, fg, 0);
}

static uint32_t arrow(int color)
{
    static const uint16_t heads[LUDO_SEATS] = {0x25BA, 0x25BC, 0x25C4, 0x25B2};
    return heads[color];
}

static void draw_track(const BoardView *v, const Theme *t)
{
    int i, color;

    for (i = 0; i < LUDO_TRACK; i++) {
        int row = track[i][0], col = track[i][1];
        Color c = (row + col) % 2 ? t->cell_a : t->cell_b;
        int star = v->rules && v->rules->safe_stars && ludo_is_star(i);

        color = i / 13;
        if (ludo_is_start(i))
            c = seat_tint(v, t, color);
        else if (star)
            c = col_mix(c, t->star, 22);
        if (i == v->flash_track)
            c = col_mix(c, t->bad, 35 + pulse(v->now_ms, 400) * 60 / 100);
        tile(t, row, col, c);
        if (ludo_is_start(i))
            mark(row, col, arrow(color), seat_color(v, t, color));
        else if (star)
            mark(row, col, 0x2605, t->star);
    }
    for (color = 0; color < LUDO_SEATS; color++) {
        int row = column[color].row, col = column[color].col;
        /* The square before the column points into it. */
        mark(row - column[color].drow, col - column[color].dcol, arrow(color),
             seat_color(v, t, color));
        for (i = LUDO_COLUMN; i < LUDO_HOME; i++) {
            Color c = seat_tint(v, t, color);
            tile(t, row, col, i % 2 ? col_mix(c, seat_color(v, t, color), 14)
                                    : c);
            row += column[color].drow;
            col += column[color].dcol;
        }
    }
}

/* Which colour's home triangle holds a point of the centre, -1..1 each way. */
static int triangle(double x, double y)
{
    double ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax > ay)
        return x < 0 ? LUDO_RED : LUDO_YELLOW;
    return y < 0 ? LUDO_GREEN : LUDO_BLUE;
}

static void draw_center(const BoardView *v, const Theme *t)
{
    int x0 = 6 * cv.cw, y0 = 12 * cv.ch, w = 3 * cv.cw, h = 6 * cv.ch;
    int x, y, i, j;

    if (cv.mono) {
        plate(x0, y0 / 2, w, h / 2, t->bg);
        mark(6, 6, 0x2572, t->text);
        mark(8, 8, 0x2572, t->text);
        mark(6, 8, 0x2571, t->text);
        mark(8, 6, 0x2571, t->text);
        mark(7, 7, 0x25C6, t->text);
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            /* Whole cells when half blocks are not available. */
            int py = cv.plain ? y / 2 * 2 : y, ph = cv.plain ? 2 : 1;
            int r = 0, g = 0, b = 0;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    int in = !cv.smooth || cv.plain; /* sample the middle */
                    double u = in ? x + 0.5 : x + (i + 0.5) / 4;
                    double q = in ? py + 0.5 * ph : py + (j + 0.5) / 4;
                    Color c = seat_color(v, t, triangle(u * 2 / w - 1,
                                                        q * 2 / h - 1));
                    r += (int)(c >> 16) & 255;
                    g += (int)(c >> 8) & 255;
                    b += (int)c & 255;
                }
            cv.px[y0 + y][x0 + x] = RGB(r / 16, g / 16, b / 16);
        }
}

static void yard_outline(const BoardView *v, const Theme *t, int color)
{
    int x0 = yard_col[color] * cv.cw, y0 = yard_row[color] * cv.ch;
    int x1 = x0 + 6 * cv.cw - 1, y1 = y0 + 6 * cv.ch - 1, i;
    int turn = v->turn == color;
    uint8_t attr = turn ? ATTR_BOLD : v->seated[color] ? 0 : ATTR_DIM;
    const char *name = ludo_color_name[color];

    plate(x0, y0, x1 - x0 + 1, y1 - y0 + 1, t->bg);
    for (i = x0 + 1; i < x1; i++) {
        set_glyph(i, y0, turn ? 0x2550 : 0x2500, t->text, attr);
        set_glyph(i, y1, turn ? 0x2550 : 0x2500, t->text, attr);
    }
    for (i = y0 + 1; i < y1; i++) {
        set_glyph(x0, i, turn ? 0x2551 : 0x2502, t->text, attr);
        set_glyph(x1, i, turn ? 0x2551 : 0x2502, t->text, attr);
    }
    set_glyph(x0, y0, turn ? 0x2554 : 0x256D, t->text, attr);
    set_glyph(x1, y0, turn ? 0x2557 : 0x256E, t->text, attr);
    set_glyph(x0, y1, turn ? 0x255A : 0x2570, t->text, attr);
    set_glyph(x1, y1, turn ? 0x255D : 0x256F, t->text, attr);
    set_glyph(x0 + 2, y0, ' ', t->text, 0);
    for (i = 0; name[i]; i++)
        set_glyph(x0 + 3 + i, y0, (uint32_t)(unsigned char)name[i], t->text,
                  attr);
    set_glyph(x0 + 3 + i, y0, ' ', t->text, 0);
}

static void draw_yard(const BoardView *v, const Theme *t, int color)
{
    int x0 = yard_col[color] * cv.cw, y0 = yard_row[color] * cv.ch * 2;
    int w = 6 * cv.cw, h = 12 * cv.ch, token;
    /* The frame is half a square thick. */
    double fx = cv.cw / 2.0, fy = cv.ch, r = cv.ch;
    Color frame = seat_color(v, t, color), inner = seat_tint(v, t, color);

    if (cv.mono) {
        yard_outline(v, t, color);
    } else if (cv.plain) {
        plate(x0, y0 / 2, w, h / 2, frame);
        plate(x0 + cv.cw / 2, y0 / 2 + (cv.ch + 1) / 2, w - cv.cw / 2 * 2,
              h / 2 - (cv.ch + 1) / 2 * 2, inner);
    } else {
        if (v->turn == color) {
            frame = col_mix(frame, t->text, cv.beat * 45 / 100);
            inner = col_mix(inner, t->seat[color], 6 + cv.beat * 22 / 100);
        }
        round_rect(x0, y0, w, h, r, frame, 100);
        round_rect(x0 + fx, y0 + fy, w - 2 * fx, h - 2 * fy, r, inner, 100);
    }
    for (token = 0; token < LUDO_TOKENS; token++) {
        int row, col;
        Color hole = col_mix(inner, BLACK, 28);
        board_square(color, LUDO_YARD, token, &row, &col);
        if (cv.plain) {
            set_glyph(col * cv.cw, row * cv.ch + cv.ch / 2, '(', t->text,
                      ATTR_DIM);
            set_glyph(col * cv.cw + cv.cw - 1, row * cv.ch + cv.ch / 2, ')',
                      t->text, ATTR_DIM);
        } else {
            double cx = (col + 0.5) * cv.cw, cy = (row + 0.5) * cv.ch * 2;
            if (cv.ch == 1)
                round_rect(cx - 1.5, cy - 1, 3, 2, 0.6, hole, 100);
            else
                disc(cx, cy, cv.cw * 0.72, hole, 100);
        }
    }
}

/* ---- tokens ------------------------------------------------------------ */

typedef enum { REST, MOVABLE, CHOSEN, MOVING } Mood;

typedef struct {
    Color body, edge, shine, ink; /* ink = text on the body */
} Skin;

static Skin skin_of(const Theme *t, int color)
{
    Skin s;
    s.body = cv.mono ? t->text : t->seat[color];
    s.edge = col_mix(s.body, BLACK, 55);
    s.shine = col_mix(s.body, WHITE, 55);
    s.ink = cv.mono ? t->bg : col_on(s.body);
    return s;
}

static Mood mood_of(const BoardView *v, const Piece *p)
{
    unsigned can = p->color == v->pick_color ? p->tokens & v->pick_mask : 0;
    if (!can)
        return REST;
    return v->pick_sel >= 0 && (can >> v->pick_sel & 1) ? CHOSEN : MOVABLE;
}

static int lowest(unsigned bits)
{
    int i = 0;
    while (!(bits >> i & 1))
        i++;
    return i;
}

/* What is written on a piece: the token number while choosing, a raised count
 * for a group, otherwise nothing, or the colour's initial in plain mode. */
static uint32_t label_of(const BoardView *v, const Piece *p, Mood mood)
{
    static const uint16_t raised[] = {0x20, 0x20, 0xB2, 0xB3, 0x2074};
    if (mood == CHOSEN)
        return (uint32_t)('1' + v->pick_sel);
    if (mood == MOVABLE)
        return (uint32_t)('1' + lowest(p->tokens & v->pick_mask));
    if (p->count > 1)
        return raised[p->count];
    if (cv.plain)
        return (uint32_t)(unsigned char)ludo_color_name[p->color][0];
    return ' ';
}

/* Tint the square under a token that wants attention. */
static void halo(int row, int col, Mood mood)
{
    int x = col * cv.cw, y = row * cv.ch * 2, i, j;
    int strength = mood == MOVABLE ? 12 + cv.beat * 40 / 100 : 92;
    Color ring = col_on(cv.px[y + cv.ch][x + cv.cw / 2]);

    if (mood == REST || cv.mono)
        return;
    for (j = 0; j < cv.ch * 2; j++)
        for (i = 0; i < cv.cw; i++)
            cv.px[y + j][x + i] = col_mix(cv.px[y + j][x + i], ring, strength);
}

/* A round token centred on cx, cy, in pixels. */
static void ball(double cx, double cy, double r, const Skin *s)
{
    if (r > 2.2) {
        disc(cx + 0.7, cy + 0.7, r, BLACK, 40);
        disc(cx, cy, r, s->edge, 100);
        disc(cx, cy, r - 0.65, s->body, 100);
        disc(cx - 0.9, cy - 1.0, 0.9, s->shine, 85);
    } else {
        disc(cx, cy, r, s->body, 100);
        disc(cx - r * 0.4, cy - r * 0.4, r * 0.4, s->shine, 60);
    }
}

static void draw_single(const Theme *t, int row, int col, const Skin *s,
                        uint32_t label, Mood mood)
{
    int x = col * cv.cw, y = row * cv.ch, lx, ly;
    int attr = ATTR_BOLD;

    (void)t;
    piece_cell(cv.ch == 1 ? BOARD_SMALL : cv.ch == 2 ? BOARD_MEDIUM
                                                     : BOARD_LARGE,
               1, 0, &lx, &ly);
    if (cv.plain) {
        plate(x, y + cv.ch / 2, cv.cw, 1, s->body);
        set_glyph(x, y + cv.ch / 2, mood == CHOSEN ? '>' : '(', s->ink,
                  ATTR_BOLD);
        set_glyph(x + cv.cw - 1, y + cv.ch / 2, mood == CHOSEN ? '<' : ')',
                  s->ink, ATTR_BOLD);
        set_glyph(x + 1, y + cv.ch / 2, label, s->ink, ATTR_BOLD);
        return;
    }
    plate(x, y, cv.cw, cv.ch, cv.px[y * 2 + cv.ch][x + cv.cw / 2]);
    if (cv.ch == 1) {
        set_glyph(x, y, 0x2590, s->body, 0);
        plate(x + 1, y, 1, 1, s->body);
        set_glyph(x + 2, y, 0x258C, s->body, 0);
    } else if (cv.ch == 2) {
        ball(x + 2, y * 2 + 2, 2, s);
    } else {
        ball(x + 2.5, y * 2 + 3, mood == REST ? 2.6 : 2.9, s);
    }
    if (label != ' ')
        set_glyph(x + lx, y + ly, label, s->ink, (uint8_t)attr);
}

static void draw_pile(const BoardView *v, const Theme *t, int row, int col,
                      const Pile *p)
{
    int i, x = col * cv.cw, y = row * cv.ch;
    Mood best = REST;

    for (i = 0; i < p->n; i++)
        if (mood_of(v, &p->piece[i]) > best)
            best = mood_of(v, &p->piece[i]);
    plate(x, y, cv.cw, cv.ch, cv.px[y * 2 + cv.ch][x + cv.cw / 2]);
    halo(row, col, best);
    if (p->n == 1 && p->piece[0].count == 1) {
        Skin s = skin_of(t, p->piece[0].color);
        draw_single(t, row, col, &s, label_of(v, &p->piece[0], best), best);
        return;
    }
    for (i = 0; i < p->n; i++) {
        Skin s = skin_of(t, p->piece[i].color);
        Mood mood = mood_of(v, &p->piece[i]);
        uint32_t label = label_of(v, &p->piece[i], mood);
        int lx, ly;
        piece_cell(v->size, p->n, i, &lx, &ly);
        if (cv.ch == 3 && !cv.plain) {
            double cx = p->n == 3 && i == 2 ? 2.5 : i % 2 ? 4.5 : 1.5;
            double cy = p->n <= 2 ? 3 : i / 2 ? 4.5 : 1.5;
            ball(x + cx, y * 2 + cy, 1.5, &s);
        } else if (cv.ch == 2 && !cv.plain) {
            if (label == ' ') {
                set_glyph(x + lx, y + ly, 0x25CF, s.body, 0);
                continue;
            }
            plate(x + lx, y + ly, 1, 1, s.body);
            set_glyph(x + (lx ? 2 : 1), y + ly, lx ? 0x2590 : 0x258C, s.body,
                      0);
        } else {
            if (label == ' ') {
                set_glyph(x + lx, y + ly, 0x25CF, s.body, 0);
                continue;
            }
            plate(x + lx, y + ly, 1, 1, s.body);
        }
        if (label != ' ')
            set_glyph(x + lx, y + ly, label, s.ink, ATTR_BOLD);
    }
}

static void draw_ghost(const BoardView *v, const Theme *t)
{
    int row, col, x, y;
    Color c, under;

    if (v->pick_color < 0 || v->pick_sel < 0 || v->ghost_pos < 0)
        return;
    c = t->seat[v->pick_color];
    board_square(v->pick_color, v->ghost_pos, v->pick_sel, &row, &col);
    x = col * cv.cw;
    y = row * cv.ch;
    under = cv.px[y * 2 + cv.ch][x + cv.cw / 2];
    if (cv.plain) {
        set_glyph(x, y + cv.ch / 2, '{', t->text, ATTR_BOLD);
        set_glyph(x + cv.cw - 1, y + cv.ch / 2, '}', t->text, ATTR_BOLD);
        return;
    }
    under = col_mix(under, c, 25 + cv.beat * 25 / 100);
    plate(x, y, cv.cw, cv.ch, under);
    if (cv.ch == 1) {
        set_glyph(x, y, '[', c, ATTR_BOLD);
        set_glyph(x + 1, y, 0x25CB, c, ATTR_BOLD);
        set_glyph(x + 2, y, ']', c, ATTR_BOLD);
    } else {
        disc(x + cv.cw / 2.0, y * 2 + cv.ch, cv.cw * 0.48, c, 100);
        disc(x + cv.cw / 2.0, y * 2 + cv.ch, cv.cw * 0.48 - 1, under, 100);
    }
}

static void draw_tokens(const BoardView *v, const Theme *t)
{
    uint8_t done[GRID][GRID];
    int color, token, row, col;

    memset(done, 0, sizeof done);
    for (color = 0; color < LUDO_SEATS; color++)
        for (token = 0; v->seated[color] && token < LUDO_TOKENS; token++) {
            Pile p;
            board_square(color, v->pos[color][token], token, &row, &col);
            if (is_moving(v, color, token) || done[row][col])
                continue;
            done[row][col] = 1;
            find_pile(v, row, col, &p);
            draw_pile(v, t, row, col, &p);
        }
    if (v->moving_color >= 0 && v->moving_token >= 0) {
        Skin s = skin_of(t, v->moving_color);
        board_square(v->moving_color,
                     v->pos[v->moving_color][v->moving_token],
                     v->moving_token, &row, &col);
        halo(row, col, MOVING);
        draw_single(t, row, col, &s, ' ', MOVING);
    }
}

void board_draw(const BoardView *v, const Theme *t)
{
    int color, x, y;

    memset(cv.glyph, 0, sizeof cv.glyph);
    cv.cw = cell_w[v->size];
    cv.ch = cell_h[v->size];
    board_dims(v->size, &cv.w, &cv.h);
    cv.mono = scr_depth() == DEPTH_MONO;
    cv.plain = cv.mono || scr_ascii();
    cv.smooth = scr_depth() > DEPTH_16 && !cv.plain;
    cv.beat = pulse(v->now_ms, 1400);

    for (y = 0; y < cv.h * 2; y++)
        for (x = 0; x < cv.w; x++)
            cv.px[y][x] = cv.mono ? t->bg : t->board;
    for (color = 0; color < LUDO_SEATS; color++)
        draw_yard(v, t, color);
    draw_track(v, t);
    draw_center(v, t);
    draw_ghost(v, t);
    draw_tokens(v, t);
    flush(v->x, v->y);
}
