/* rng.h - small, fast, unbiased random numbers (xoshiro256**). */
#ifndef CLUDO_RNG_H
#define CLUDO_RNG_H

#include <stdint.h>

typedef struct {
    uint64_t s[4];
} Rng;

void rng_seed(Rng *r, uint64_t seed);   /* reproducible sequence            */
void rng_seed_os(Rng *r);               /* seeded from plat_entropy()       */
uint64_t rng_next(Rng *r);
uint32_t rng_below(Rng *r, uint32_t n); /* uniform in [0, n), no modulo bias */
int rng_die(Rng *r);                    /* uniform in 1..6                  */

#endif
