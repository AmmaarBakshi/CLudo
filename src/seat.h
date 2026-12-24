/* seat.h - who controls each colour. Shared by matches, saves and LAN play. */
#ifndef CLUDO_SEAT_H
#define CLUDO_SEAT_H

#include <stdint.h>

#include "engine.h"

#define NAME_CAP 17 /* bytes, including the terminator */

typedef enum {
    SEAT_CLOSED, /* colour not in play                         */
    SEAT_OPEN,   /* LAN lobby only: waiting for somebody       */
    SEAT_LOCAL,  /* a person at this keyboard (on the host)    */
    SEAT_REMOTE, /* a person on another device                 */
    SEAT_BOT,    /* computer player                            */
    SEAT_KINDS
} SeatKind;

typedef struct {
    uint8_t kind;   /* SeatKind                                             */
    uint8_t level;  /* AiLevel, for SEAT_BOT                                */
    uint8_t online; /* SEAT_REMOTE: connected; while 0 a bot fills in       */
    uint8_t ready;  /* SEAT_REMOTE: pressed ready in the lobby              */
    char name[NAME_CAP];
} Seat;

#endif
