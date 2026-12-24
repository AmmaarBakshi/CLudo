/* rng.c - xoshiro256** by Blackman and Vigna, seeded through splitmix64. */
#include "rng.h"
#include "plat.h"

static uint64_t rotl(uint64_t x, int k)
{
    return (x << k) | (x >> (64 - k));
}

/* Spreads a small seed over the whole state; never yields the all-zero state
 * that xoshiro cannot leave. */
static uint64_t splitmix(uint64_t *x)
{
    uint64_t z = (*x += UINT64_C(0x9E3779B97F4A7C15));
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

void rng_seed(Rng *r, uint64_t seed)
{
    int i;
    for (i = 0; i < 4; i++)
        r->s[i] = splitmix(&seed);
}

void rng_seed_os(Rng *r)
{
    uint64_t raw[4] = {0, 0, 0, 0};
    int i;
    plat_entropy(raw, sizeof raw);
    /* Mixing keeps the state good even if the entropy source is weak. */
    rng_seed(r, raw[0]);
    for (i = 1; i < 4; i++)
        r->s[i] ^= raw[i];
    if (!(r->s[0] | r->s[1] | r->s[2] | r->s[3]))
        rng_seed(r, 1);
}

uint64_t rng_next(Rng *r)
{
    uint64_t *s = r->s;
    uint64_t result = rotl(s[1] * 5, 7) * 9;
    uint64_t t = s[1] << 17;

    s[2] ^= s[0];
    s[3] ^= s[1];
    s[1] ^= s[2];
    s[0] ^= s[3];
    s[2] ^= t;
    s[3] = rotl(s[3], 45);
    return result;
}

/* Lemire's multiply-shift: the high half of x*n is the result, and the few
 * low halves that would favour some results are rejected. */
uint32_t rng_below(Rng *r, uint32_t n)
{
    uint64_t m;
    uint32_t reject;
    if (n < 2)
        return 0;
    reject = (0u - n) % n; /* 2^32 mod n */
    do {
        m = (rng_next(r) >> 32) * n;
    } while ((uint32_t)m < reject);
    return (uint32_t)(m >> 32);
}

int rng_die(Rng *r)
{
    return (int)rng_below(r, 6) + 1;
}
