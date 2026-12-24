#include "check.h"
#include "../src/rng.h"

static void generator_matches_the_reference(void)
{
    static const uint64_t want[] = {
        UINT64_C(11520), UINT64_C(0), UINT64_C(1509978240),
        UINT64_C(1215971899390074240), UINT64_C(1216172134540287360),
        UINT64_C(607988272756665600), UINT64_C(16172922978634559625),
        UINT64_C(8476171486693032832)
    };
    Rng r = {{1, 2, 3, 4}};
    size_t i;
    for (i = 0; i < sizeof want / sizeof want[0]; i++)
        CHECK(rng_next(&r) == want[i]);
}

static void seeding_matches_splitmix64(void)
{
    Rng r;
    rng_seed(&r, 0);
    CHECK(r.s[0] == UINT64_C(0xE220A8397B1DCDAF));
    CHECK(r.s[1] == UINT64_C(0x6E789E6AA1B965F4));
    CHECK(r.s[2] == UINT64_C(0x06C45D188009454F));
    CHECK(r.s[3] == UINT64_C(0xF88BB8A8724C81EC));
}

static void same_seed_same_sequence(void)
{
    Rng a, b, c;
    int i, differs = 0;
    rng_seed(&a, 42);
    rng_seed(&b, 42);
    rng_seed(&c, 43);
    for (i = 0; i < 1000; i++) {
        uint64_t x = rng_next(&a);
        CHECK(x == rng_next(&b));
        differs += x != rng_next(&c);
    }
    CHECK(differs > 990);
}

static void os_seeds_differ(void)
{
    Rng a, b;
    rng_seed_os(&a);
    rng_seed_os(&b);
    CHECK(memcmp(&a, &b, sizeof a) != 0);
    CHECK((a.s[0] | a.s[1] | a.s[2] | a.s[3]) != 0);
}

static void below_stays_in_range(void)
{
    static const uint32_t ns[] = {1, 2, 3, 6, 7, 100, 0x80000001u, 0xFFFFFFFFu};
    Rng r;
    size_t i;
    int k;
    rng_seed(&r, 7);
    CHECK_INT(rng_below(&r, 0), 0);
    for (i = 0; i < sizeof ns / sizeof ns[0]; i++)
        for (k = 0; k < 2000; k++)
            if (rng_below(&r, ns[i]) >= ns[i])
                CHECK(!"rng_below out of range");
    CHECK_INT(rng_below(&r, 1), 0);
}

/* A plain modulo or an unrejected multiply gives one third of this range
 * twice the weight of the rest, so bias would be impossible to miss. */
static void below_has_no_bias(void)
{
    const uint32_t n = 3u << 30;
    const int draws = 300000;
    int third[3] = {0, 0, 0}, mod3[3] = {0, 0, 0};
    int i;
    Rng r;
    rng_seed(&r, 8);
    for (i = 0; i < draws; i++) {
        uint32_t x = rng_below(&r, n);
        third[x >> 30]++;
        mod3[x % 3]++;
    }
    for (i = 0; i < 3; i++) {
        CHECK(third[i] > draws / 3 - 1300 && third[i] < draws / 3 + 1300);
        CHECK(mod3[i] > draws / 3 - 1300 && mod3[i] < draws / 3 + 1300);
    }
}

/* Chi-square over faces (5 degrees of freedom) and over consecutive pairs
 * (35). The limits are the 99.99% points; the seeds are fixed. */
static void die_is_uniform(void)
{
    const int rolls = 600000;
    int face[7] = {0}, pair[36] = {0};
    double chi = 0, chi2 = 0;
    int i, prev = 0;
    Rng r;
    rng_seed(&r, 2024);
    for (i = 0; i < rolls; i++) {
        int d = rng_die(&r);
        if (d < 1 || d > 6) {
            CHECK(!"die out of range");
            return;
        }
        face[d]++;
        if (i & 1)
            pair[(prev - 1) * 6 + d - 1]++;
        prev = d;
    }
    for (i = 1; i <= 6; i++) {
        double e = rolls / 6.0, x = face[i] - e;
        chi += x * x / e;
    }
    for (i = 0; i < 36; i++) {
        double e = rolls / 72.0, x = pair[i] - e;
        chi2 += x * x / e;
    }
    CHECK(chi < 25.7);
    CHECK(chi2 < 76.5);
}

int main(void)
{
    RUN(generator_matches_the_reference);
    RUN(seeding_matches_splitmix64);
    RUN(same_seed_same_sequence);
    RUN(os_seeds_differ);
    RUN(below_stays_in_range);
    RUN(below_has_no_bias);
    RUN(die_is_uniform);
    return CHECK_REPORT("rng");
}
