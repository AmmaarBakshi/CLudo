/* Decoding of terminal input, one byte at a time as it may arrive. */
#include "check.h"
#include "../src/keys.h"
#include "../src/rng.h"
#include "../src/text.h"

/* Feed a string and write the resulting events as readable words. */
static const char *decode(const char *bytes)
{
    static const char *const names[] = {
        "none", "char", "enter", "esc", "tab", "backtab", "backspace",
        "delete", "up", "down", "left", "right", "home", "end", "pgup",
        "pgdn", "click", "hover", "wheelup", "wheeldown", "resize", "quit"
    };
    static char out[512];
    KeyDecoder d;
    size_t n = 0;
    Key k;
    int more = 1;

    memset(&d, 0, sizeof d);
    out[0] = '\0';
    while (more) {
        int got;
        if (*bytes) {
            got = keys_feed(&d, (unsigned char)*bytes++, &k);
        } else { /* the input fell silent */
            got = keys_patience(&d) ? keys_expire(&d, &k) : 0;
            more = 0;
        }
        if (!got)
            continue;
        if (n)
            out[n++] = ' ';
        if (k.type == KEY_CHAR) {
            n += (size_t)utf8_encode(k.ch, out + n);
            out[n] = '\0';
        } else if (k.type >= KEY_CLICK && k.type <= KEY_WHEEL_DOWN) {
            n += (size_t)snprintf(out + n, sizeof out - n, "%s@%d,%d",
                                  names[k.type], k.x, k.y);
        } else {
            n += (size_t)snprintf(out + n, sizeof out - n, "%s",
                                  names[k.type]);
        }
    }
    return out;
}

static void plain_keys(void)
{
    CHECK_STR(decode("aZ 7"), "a Z   7");
    CHECK_STR(decode("\r\n\t\x7f\x08\x03"),
              "enter enter tab backspace backspace quit");
    CHECK_STR(decode("\x01\x02\x04\x1a\x1f"), "");
}

static void cursor_keys(void)
{
    CHECK_STR(decode("\x1b[A\x1b[B\x1b[C\x1b[D"), "up down right left");
    CHECK_STR(decode("\x1bOA\x1bOB\x1bOC\x1bOD"), "up down right left");
    CHECK_STR(decode("\x1b[1;5A\x1b[1;2B\x1b[1;3C\x1bO5D"),
              "up down right left");
    CHECK_STR(decode("\x1b[a\x1bOb"), "up down");
}

static void navigation_keys(void)
{
    CHECK_STR(decode("\x1b[H\x1b[1~\x1b[7~\x1bOH\x1b[1;5H"),
              "home home home home home");
    CHECK_STR(decode("\x1b[F\x1b[4~\x1b[8~\x1bOF"), "end end end end");
    CHECK_STR(decode("\x1b[5~\x1b[6~\x1b[3~\x1b[3;5~\x1b[5;2~"),
              "pgup pgdn delete delete pgup");
    CHECK_STR(decode("\x1b[7$\x1b[8^\x1b[3@"), "home end delete");
    CHECK_STR(decode("\x1b[Z\x1b[1;2Z"), "backtab backtab");
    CHECK_STR(decode("\x1bOM\x1bOp\x1bOy"), "enter 0 9");
}

static void escape_alone_and_combined(void)
{
    CHECK_STR(decode("\x1b"), "esc");
    CHECK_STR(decode("\x1b\x1b"), "esc esc");
    CHECK_STR(decode("\x1b\x1b[A"), "esc up");
    CHECK_STR(decode("\x1bq"), "");    /* Alt+Q must not quit */
    CHECK_STR(decode("\x1bqx"), "x");
    CHECK_STR(decode("\x1b\x03"), "quit");
    CHECK_STR(decode("\x1b["), "");    /* unfinished: dropped */
}

static void unknown_sequences_are_swallowed(void)
{
    CHECK_STR(decode("\x1b[15~\x1b[24;2~x"), "x");      /* F5, Shift+F12  */
    CHECK_STR(decode("\x1b[[Ax\x1bOPy"), "x y");        /* F1 variants    */
    CHECK_STR(decode("\x1b[200~hi\x1b[201~"), "h i");   /* pasted text    */
    CHECK_STR(decode("\x1b[I\x1b[Ox"), "x");            /* focus changes  */
    CHECK_STR(decode("\x1b[?62;1;4cx"), "x");           /* attributes     */
    CHECK_STR(decode("\x1b[24;80Rx"), "x");             /* cursor report  */
    CHECK_STR(decode("\x1b]11;rgb:0/0/0\x07x"), "x");   /* colour, BEL    */
    CHECK_STR(decode("\x1b]11;rgb:0/0/0\x1b\\x"), "x"); /* colour, ST     */
    CHECK_STR(decode("\x1bP1$r0m\x1b\\x"), "x");
    CHECK_STR(decode("\x1b[M !!x"), "x");               /* old mouse      */
}

static void broken_sequences_recover(void)
{
    CHECK_STR(decode("\x1b[12\x1b[A"), "up");
    CHECK_STR(decode("\x1b[1;\x03x"), "quit x");
    CHECK_STR(decode("\x1b[<0;5\rx"), "enter x");
    CHECK_STR(decode("\x1b[1111111111111111111111111111111111111111111;5Ax"),
              "up x");
}

static void sgr_mouse(void)
{
    CHECK_STR(decode("\x1b[<0;1;1M\x1b[<0;1;1m"), "click@0,0");
    CHECK_STR(decode("\x1b[<0;300;120M"), "click@299,119");
    CHECK_STR(decode("\x1b[<35;10;5M\x1b[<32;11;5M"), "hover@9,4 hover@10,4");
    CHECK_STR(decode("\x1b[<64;3;4M\x1b[<65;3;4M"),
              "wheelup@2,3 wheeldown@2,3");
    CHECK_STR(decode("\x1b[<16;2;2M"), "click@1,1"); /* with Ctrl */
    CHECK_STR(decode("\x1b[<1;2;2M\x1b[<2;2;2M\x1b[<66;2;2M"), "");
}

static void bad_mouse_reports_are_ignored(void)
{
    CHECK_STR(decode("\x1b[<0;0;5M\x1b[<0;5;0M"), "");
    CHECK_STR(decode("\x1b[<M\x1b[<0M\x1b[<0;1M\x1b[<0;1;2;3M"), "");
    CHECK_STR(decode("\x1b[<;;M\x1b[<0;-1;2M"), "");
    CHECK_STR(decode("\x1b[<0;99999999999;1M"), "");
}

static void utf8_across_reads(void)
{
    CHECK_STR(decode("caf\xC3\xA9"), "c a f \xC3\xA9");
    CHECK_STR(decode("\xE2\x82\xAC\xF0\x9F\x8E\xB2"),
              "\xE2\x82\xAC \xF0\x9F\x8E\xB2");
}

static void bad_utf8_is_dropped(void)
{
    CHECK_STR(decode("\xFF\xFE\x80x"), "x");
    CHECK_STR(decode("\xC3x"), "x");
    CHECK_STR(decode("\xE2\x82\x1b[A"), "up");
    CHECK_STR(decode("\xC2\x9Bx"), "x");         /* C1 control            */
    CHECK_STR(decode("\xED\xA0\x80x"), "x");     /* half a surrogate pair */
    CHECK_STR(decode("\xE0\x80\xAFx"), "x");     /* overlong '/'          */
    CHECK_STR(decode("\xF4\x90\x80\x80x"), "x"); /* beyond U+10FFFF       */
}

static void random_bytes_never_leak_controls(void)
{
    static const char common[] = "\x1b[O<;M~0159A$\xC3\xE2\x80";
    KeyDecoder d;
    Rng rng;
    int i, bad = 0;

    memset(&d, 0, sizeof d);
    rng_seed(&rng, 12345);
    for (i = 0; i < 400000; i++) {
        unsigned r = rng_next(&rng);
        unsigned char b = r & 0x10000
                              ? (unsigned char)common[r % (sizeof common - 1)]
                              : (unsigned char)r;
        Key k;
        if (!keys_feed(&d, b, &k))
            continue;
        if (k.type <= KEY_NONE || k.type > KEY_QUIT ||
            (k.type == KEY_CHAR) != (k.ch != 0) ||
            (k.type == KEY_CHAR && !keys_printable(k.ch)) || k.x < 0 ||
            k.y < 0)
            bad++;
    }
    CHECK_INT(bad, 0);
}

/* A pretend environment: NAME=value pairs. */
static const char *const *fake_env;

static char *fake_getenv(const char *name)
{
    static char value[64];
    size_t n = strlen(name);
    const char *const *e;
    for (e = fake_env; *e; e++) {
        if (strncmp(*e, name, n) == 0 && (*e)[n] == '=') {
            text_copy(value, sizeof value, *e + n + 1);
            return value;
        }
    }
    return NULL;
}

static int depth_with(const char *a, const char *b)
{
    const char *vars[3];
    ColorDepth depth;
    vars[0] = a;
    vars[1] = b;
    vars[2] = NULL;
    fake_env = vars;
    if (!keys_depth_override(fake_getenv, &depth))
        depth = keys_depth_guess(fake_getenv);
    return (int)depth;
}

static void colour_depth_from_environment(void)
{
    CHECK_INT(depth_with("TERM=xterm-256color", NULL), DEPTH_256);
    CHECK_INT(depth_with("TERM=xterm-256color", "COLORTERM=truecolor"),
              DEPTH_TRUE);
    CHECK_INT(depth_with("TERM=xterm", "WT_SESSION=1b2c"), DEPTH_TRUE);
    CHECK_INT(depth_with("TERM=xterm-kitty", NULL), DEPTH_TRUE);
    CHECK_INT(depth_with("TERM=linux", NULL), DEPTH_16);
    CHECK_INT(depth_with("TERM=vt100", NULL), DEPTH_MONO);
    CHECK_INT(depth_with(NULL, NULL), DEPTH_16);
}

static void colour_depth_overrides(void)
{
    CHECK_INT(depth_with("NO_COLOR=1", "COLORTERM=truecolor"), DEPTH_MONO);
    CHECK_INT(depth_with("NO_COLOR=", "COLORTERM=truecolor"), DEPTH_TRUE);
    CHECK_INT(depth_with("CLUDO_COLOR=16", "NO_COLOR=1"), DEPTH_16);
    CHECK_INT(depth_with("CLUDO_COLOR=256", "COLORTERM=truecolor"),
              DEPTH_256);
    CHECK_INT(depth_with("CLUDO_COLOR=true", "TERM=vt100"), DEPTH_TRUE);
    CHECK_INT(depth_with("CLUDO_COLOR=mono", "COLORTERM=truecolor"),
              DEPTH_MONO);
    CHECK_INT(depth_with("CLUDO_COLOR=purple", "TERM=linux"), DEPTH_16);
}

int main(void)
{
    RUN(plain_keys);
    RUN(cursor_keys);
    RUN(navigation_keys);
    RUN(escape_alone_and_combined);
    RUN(unknown_sequences_are_swallowed);
    RUN(broken_sequences_recover);
    RUN(sgr_mouse);
    RUN(bad_mouse_reports_are_ignored);
    RUN(utf8_across_reads);
    RUN(bad_utf8_is_dropped);
    RUN(random_bytes_never_leak_controls);
    RUN(colour_depth_from_environment);
    RUN(colour_depth_overrides);
    return CHECK_REPORT("keys");
}
