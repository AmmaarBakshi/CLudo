/* check.h - a tiny test harness. Each test file is its own program. */
#ifndef CLUDO_CHECK_H
#define CLUDO_CHECK_H

#include <stdio.h>
#include <string.h>

static int check_total, check_failed;

#define CHECK(cond)                                                        \
    do {                                                                   \
        check_total++;                                                     \
        if (!(cond)) {                                                     \
            check_failed++;                                                \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
        }                                                                  \
    } while (0)

#define CHECK_INT(got, want)                                               \
    do {                                                                   \
        long long g_ = (long long)(got), w_ = (long long)(want);           \
        check_total++;                                                     \
        if (g_ != w_) {                                                    \
            check_failed++;                                                \
            printf("  FAIL %s:%d: %s = %lld, want %lld\n", __FILE__,       \
                   __LINE__, #got, g_, w_);                                \
        }                                                                  \
    } while (0)

#define CHECK_STR(got, want)                                               \
    do {                                                                   \
        const char *g_ = (got), *w_ = (want);                              \
        check_total++;                                                     \
        if (strcmp(g_, w_) != 0) {                                         \
            check_failed++;                                                \
            printf("  FAIL %s:%d: %s = \"%s\", want \"%s\"\n", __FILE__,   \
                   __LINE__, #got, g_, w_);                                \
        }                                                                  \
    } while (0)

#define RUN(fn)                                                            \
    do {                                                                   \
        int before_ = check_failed;                                        \
        fn();                                                              \
        printf("  %s %s\n", check_failed == before_ ? "ok  " : "FAIL",     \
               #fn);                                                       \
    } while (0)

#define CHECK_REPORT(name)                                                 \
    (printf("%s: %d checks, %d failed\n", name, check_total,               \
            check_failed),                                                 \
     check_failed ? 1 : 0)

#endif
