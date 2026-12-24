/* board.h - the Ludo board: geometry, drawing and mouse hit-testing. */
#ifndef CLUDO_BOARD_H
#define CLUDO_BOARD_H

#include <stdint.h>

#include "engine.h"
#include "theme.h"
#include "widgets.h"

/* The board is a 15x15 grid. Each square is cw x ch terminal cells. */
typedef enum {
    BOARD_SMALL,  /* 3x1 -> 45x15 */
    BOARD_MEDIUM, /* 4x2 -> 60x30 */
    BOARD_LARGE   /* 6x3 -> 90x45 */
} BoardSize;

typedef struct {
    BoardSize size;
    int x, y;                 /* top-left corner on screen                 */
    const LudoRules *rules;   /* for star squares                          */
    uint8_t seated[LUDO_SEATS];
    int8_t pos[LUDO_SEATS][LUDO_TOKENS]; /* what to show; the caller animates
                                            tokens by changing this copy    */
    int turn;                 /* seat whose yard glows, or -1              */
    int pick_color;           /* colour the player is choosing from, or -1 */
    unsigned pick_mask;       /* tokens that may be chosen: numbered, pulse */
    int pick_sel;             /* highlighted token, or -1                  */
    int ghost_pos;            /* landing square of pick_sel, or
                                 LUDO_YARD - 1 for none                    */
    int moving_color, moving_token; /* drawn on top with emphasis, or -1   */
    int flash_track;          /* shared-track square to flash, or -1       */
    uint64_t now_ms;          /* drives pulsing                            */
} BoardView;

void board_view_init(BoardView *v); /* sensible "nothing selected" values */
void board_dims(BoardSize size, int *w, int *h);

/* Grid square (0..14) for a token. Yard and home squares depend on token. */
void board_square(int color, int pos, int token, int *row, int *col);

void board_draw(const BoardView *v, const Theme *t);

/* Token of pick_color within pick_mask at screen cell x,y, or -1. */
int board_hit(const BoardView *v, int x, int y);

#endif
