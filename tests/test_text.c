#include "check.h"
#include "../src/text.h"

static void clean_strips_escape_sequences(void)
{
    char out[64];
    text_clean(out, sizeof out, "\x1b[31mred\x1b[0m\x07");
    CHECK_STR(out, "[31mred[0m");
    text_clean(out, sizeof out, "a\xC2\x9B" "2Jb"); /* C1 CSI, U+009B */
    CHECK_STR(out, "a2Jb");
    text_clean(out, sizeof out, "one\r\ntwo\x7F");
    CHECK_STR(out, "onetwo");
}

static void clean_trims_and_collapses(void)
{
    char out[64];
    text_clean(out, sizeof out, "   hello \t  world   ");
    CHECK_STR(out, "hello world");
    text_clean(out, sizeof out, " \t ");
    CHECK_STR(out, "");
}

static void clean_drops_wide_zero_width_and_bidi(void)
{
    char out[64];
    text_clean(out, sizeof out, "A\xF0\x9F\x98\x80" "B"); /* emoji      */
    CHECK_STR(out, "AB");
    text_clean(out, sizeof out, "A\xE2\x80\xAE" "B");     /* RTL override */
    CHECK_STR(out, "AB");
    text_clean(out, sizeof out, "caf\xC3\xA9");
    CHECK_STR(out, "caf\xC3\xA9");
}

static void clean_never_splits_a_character(void)
{
    char out[5];
    CHECK_INT(text_clean(out, sizeof out, "abc\xC3\xA9"), 3);
    CHECK_STR(out, "abc");
    CHECK_INT(text_clean(out, sizeof out, "abcdefgh"), 4);
    CHECK_STR(out, "abcd");
}

static void malformed_utf8_is_survivable(void)
{
    const char *s = "\xC3";
    char out[16];
    CHECK_INT(utf8_next(&s), 0xFFFD);
    CHECK_INT(utf8_next(&s), 0);
    s = "\xE2\x82";
    CHECK_INT(utf8_next(&s), 0xFFFD);
    s = "\xC0\x80"; /* overlong NUL */
    CHECK_INT(utf8_next(&s), 0xFFFD);
    text_clean(out, sizeof out, "x\xFF\xFEy\xED\xA0\x80z");
    CHECK_STR(out, "xyz");
}

static void encode_round_trips(void)
{
    static const uint32_t cps[] = {0x24, 0xA2, 0x20AC, 0x10348};
    size_t i;
    for (i = 0; i < sizeof cps / sizeof cps[0]; i++) {
        char b[5] = {0};
        const char *p = b;
        utf8_encode(cps[i], b);
        CHECK_INT(utf8_next(&p), cps[i]);
        CHECK_INT(*p, 0);
    }
}

static void widths(void)
{
    CHECK_INT(text_width("\xE0\xB8\x81\xE0\xB8\xB1"), 1); /* Thai + mark   */
    CHECK_INT(text_width("\xE0\xA6\x95\xE0\xA7\x81"), 1); /* Bengali + mark */
    CHECK_INT(cp_width(0x061C), 0);               /* Arabic letter mark */
    CHECK_INT(cp_width(0x2580), 1);               /* half block         */
    CHECK_INT(cp_width(0x1F3B2), 2);              /* die                */
    CHECK_INT(text_width("abc"), 3);
    CHECK_INT(text_width("\xE2\x98\x85"), 1);     /* black star */
    CHECK_INT(text_width("\xE4\xBD\xA0"), 2);     /* CJK        */
}

int main(void)
{
    RUN(clean_strips_escape_sequences);
    RUN(clean_trims_and_collapses);
    RUN(clean_drops_wide_zero_width_and_bidi);
    RUN(clean_never_splits_a_character);
    RUN(malformed_utf8_is_survivable);
    RUN(encode_round_trips);
    RUN(widths);
    return CHECK_REPORT("text");
}
