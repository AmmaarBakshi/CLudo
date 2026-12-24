/* keys.c - decode terminal input bytes into Key events. */
#include <string.h>

#include "keys.h"
#include "text.h"

enum { ST_GROUND, ST_ESC, ST_CSI, ST_SS3, ST_SKIP, ST_STRING, ST_UTF8 };

/* A real sequence arrives in one burst, so a short wait identifies a lone
 * Esc. Once "ESC [" was seen nobody is waiting for a reaction, and a slow
 * link may still deliver the rest, so be more patient. */
#define ESC_WAIT_MS 50
#define SEQ_WAIT_MS 400

KeyType keys_control(uint32_t ch)
{
    switch (ch) {
    case 0x03: return KEY_QUIT;
    case 0x08: case 0x7F: return KEY_BACKSPACE;
    case 0x09: return KEY_TAB;
    case 0x0A: case 0x0D: return KEY_ENTER;
    case 0x1B: return KEY_ESC;
    default: return KEY_NONE;
    }
}

int keys_printable(uint32_t cp)
{
    return cp >= 0x20 && !(cp >= 0x7F && cp < 0xA0) && cp <= 0x10FFFF &&
           !(cp >= 0xD800 && cp <= 0xDFFF) && cp != 0xFFFD &&
           (cp & 0xFFFE) != 0xFFFE;
}

static int emit(Key *k, KeyType type, uint32_t ch)
{
    memset(k, 0, sizeof *k);
    k->type = type;
    k->ch = ch;
    return type != KEY_NONE;
}

/* A byte outside any sequence. */
static int ground(KeyDecoder *d, unsigned char b, Key *k)
{
    d->state = ST_GROUND;
    d->len = 0;
    if (b == 0x1B) {
        d->state = ST_ESC;
        return 0;
    }
    if (b < 0x20 || b == 0x7F)
        return emit(k, keys_control(b), 0);
    if (b < 0x80)
        return emit(k, KEY_CHAR, b);
    if (b >= 0xC2 && b <= 0xF4) {
        d->state = ST_UTF8;
        d->need = b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
        d->buf[d->len++] = b;
    }
    return 0; /* other bytes cannot start a character */
}

static int utf8_byte(KeyDecoder *d, unsigned char b, Key *k)
{
    const char *p = (const char *)d->buf;
    uint32_t cp;

    if ((b & 0xC0) != 0x80)
        return ground(d, b, k); /* cut short: b starts something new */
    d->buf[d->len++] = b;
    if (--d->need)
        return 0;
    d->buf[d->len] = '\0';
    d->state = ST_GROUND;
    cp = utf8_next(&p);
    return keys_printable(cp) ? emit(k, KEY_CHAR, cp) : 0;
}

/* Read a decimal parameter at *i, stopping at the separator. */
static int param(const KeyDecoder *d, int *i)
{
    int v = 0;
    while (*i < d->len && d->buf[*i] >= '0' && d->buf[*i] <= '9') {
        if (v < 10000)
            v = v * 10 + (d->buf[*i] - '0');
        ++*i;
    }
    return v;
}

/* "CSI < button ; x ; y M" for a press or motion, "m" for a release. */
static int sgr_mouse(const KeyDecoder *d, unsigned char final, Key *k)
{
    int i = 1, button, x, y;
    KeyType type = KEY_NONE;

    button = param(d, &i);
    if (i >= d->len || d->buf[i++] != ';')
        return 0;
    x = param(d, &i);
    if (i >= d->len || d->buf[i++] != ';')
        return 0;
    y = param(d, &i);
    if (i != d->len || x < 1 || y < 1 || x > 9999 || y > 9999 ||
        final != 'M')
        return 0;

    button &= ~(4 | 8 | 16); /* Shift, Alt and Ctrl do not matter */
    if (button == 64)
        type = KEY_WHEEL_UP;
    else if (button == 65)
        type = KEY_WHEEL_DOWN;
    else if (button >= 32 && button <= 35)
        type = KEY_HOVER;
    else if (button == 0)
        type = KEY_CLICK;
    if (!emit(k, type, 0))
        return 0;
    k->x = x - 1;
    k->y = y - 1;
    return 1;
}

/* Final letters shared by CSI and SS3; lower case is rxvt's Shift/Ctrl. */
static KeyType cursor_key(unsigned char final)
{
    switch (final) {
    case 'A': case 'a': return KEY_UP;
    case 'B': case 'b': return KEY_DOWN;
    case 'C': case 'c': return KEY_RIGHT;
    case 'D': case 'd': return KEY_LEFT;
    case 'H': return KEY_HOME;
    case 'F': return KEY_END;
    default: return KEY_NONE;
    }
}

/* "CSI n ~" as sent by VT220-style terminals. */
static KeyType numbered_key(int n)
{
    switch (n) {
    case 1: case 7: return KEY_HOME;
    case 3: return KEY_DELETE;
    case 4: case 8: return KEY_END;
    case 5: return KEY_PGUP;
    case 6: return KEY_PGDN;
    default: return KEY_NONE; /* function keys, paste markers */
    }
}

static int csi_final(KeyDecoder *d, unsigned char b, Key *k)
{
    int i = 0;

    d->state = ST_GROUND;
    if (d->len && d->buf[0] == '<')
        return sgr_mouse(d, b, k);
    if (d->len && (d->buf[0] < '0' || d->buf[0] > ';'))
        return 0; /* private reply such as "CSI ? 1 ; 2 c" */
    if (!d->len && b == 'M') {
        d->state = ST_SKIP; /* legacy mouse report: three raw bytes */
        d->need = 3;
        return 0;
    }
    if (!d->len && b == '[') {
        d->state = ST_SKIP; /* Linux console F1-F5: "CSI [ A" */
        d->need = 1;
        return 0;
    }
    if (b == '~' || b == '$' || b == '^' || b == '@')
        return emit(k, numbered_key(param(d, &i)), 0);
    if (b == 'Z')
        return emit(k, KEY_BACKTAB, 0);
    return emit(k, cursor_key(b), 0);
}

static int csi_byte(KeyDecoder *d, unsigned char b, Key *k)
{
    if (b < 0x20 || b >= 0x7F)
        return ground(d, b, k); /* broken off, e.g. by Ctrl-C */
    if (b >= 0x40 || (b == '$' && d->len)) /* "CSI 7 $" is rxvt Shift+Home */
        return csi_final(d, b, k);
    if (d->len < sizeof d->buf - 1)
        d->buf[d->len++] = b;
    return 0;
}

static int ss3_byte(KeyDecoder *d, unsigned char b, Key *k)
{
    if (b < 0x20 || b >= 0x7F)
        return ground(d, b, k);
    if (b >= '0' && b <= '9')
        return 0; /* modifier in an old xterm's "ESC O 5 A" */
    d->state = ST_GROUND;
    if (b == 'M')
        return emit(k, KEY_ENTER, 0); /* keypad in application mode */
    if (b >= 'p' && b <= 'y')
        return emit(k, KEY_CHAR, (uint32_t)(b - 'p' + '0'));
    return emit(k, cursor_key(b), 0);
}

static int esc_byte(KeyDecoder *d, unsigned char b, Key *k)
{
    d->len = 0;
    switch (b) {
    case '[': d->state = ST_CSI; return 0;
    case 'O': d->state = ST_SS3; return 0;
    case ']': case 'P': case '_': case '^': case 'X':
        d->state = ST_STRING; /* reply to a query: skip its text */
        return 0;
    case 0x1B:
        return emit(k, KEY_ESC, 0); /* and the new Esc stays pending */
    case 0x03:
        return ground(d, b, k); /* Ctrl-C must always get through */
    default:
        /* Alt+key: ignored, so it cannot trigger the plain key's action. */
        d->state = ST_GROUND;
        return 0;
    }
}

int keys_feed(KeyDecoder *d, unsigned char b, Key *k)
{
    switch (d->state) {
    case ST_ESC: return esc_byte(d, b, k);
    case ST_CSI: return csi_byte(d, b, k);
    case ST_SS3: return ss3_byte(d, b, k);
    case ST_UTF8: return utf8_byte(d, b, k);
    case ST_SKIP:
        if (--d->need == 0)
            d->state = ST_GROUND;
        return 0;
    case ST_STRING:
        if (b == 0x07)
            d->state = ST_GROUND;
        else if (b == 0x1B || b == 0x03)
            return ground(d, b, k); /* "ESC \" ends it, taken as Alt+\ */
        return 0;
    default: return ground(d, b, k);
    }
}

int keys_patience(const KeyDecoder *d)
{
    if (d->state == ST_GROUND || d->state == ST_UTF8)
        return 0;
    return d->state == ST_ESC ? ESC_WAIT_MS : SEQ_WAIT_MS;
}

int keys_expire(KeyDecoder *d, Key *k)
{
    int lone_esc = d->state == ST_ESC;
    d->state = ST_GROUND;
    return lone_esc ? emit(k, KEY_ESC, 0) : 0;
}

static int has(const char *s, const char *part)
{
    return s && strstr(s, part) != NULL;
}

int keys_depth_override(EnvFn env, ColorDepth *out)
{
    static const struct { const char *name; ColorDepth depth; } names[] = {
        {"mono", DEPTH_MONO}, {"16", DEPTH_16}, {"256", DEPTH_256},
        {"true", DEPTH_TRUE}
    };
    const char *v = env("CLUDO_COLOR");
    size_t i;

    for (i = 0; v && i < sizeof names / sizeof names[0]; i++) {
        if (strcmp(v, names[i].name) == 0) {
            *out = names[i].depth;
            return 1;
        }
    }
    v = env("NO_COLOR"); /* no-color.org: any non-empty value counts */
    if (v && *v) {
        *out = DEPTH_MONO;
        return 1;
    }
    return 0;
}

ColorDepth keys_depth_guess(EnvFn env)
{
    static const char *const true_terms[] = {
        "direct", "truecolor", "kitty", "ghostty", "alacritty", "wezterm",
        "foot"
    };
    const char *v = env("COLORTERM"); /* each call may reuse one buffer */
    size_t i;

    if (has(v, "truecolor") || has(v, "24bit"))
        return DEPTH_TRUE;
    v = env("WT_SESSION"); /* Windows Terminal, also seen from inside WSL */
    if (v && *v)
        return DEPTH_TRUE;
    v = env("TERM_PROGRAM");
    if (has(v, "iTerm") || has(v, "vscode") || has(v, "WezTerm"))
        return DEPTH_TRUE;
    v = env("TERM");
    for (i = 0; i < sizeof true_terms / sizeof true_terms[0]; i++)
        if (has(v, true_terms[i]))
            return DEPTH_TRUE;
    if (has(v, "256color"))
        return DEPTH_256;
    if (has(v, "dumb") || has(v, "mono") || has(v, "vt100") ||
        has(v, "vt220"))
        return DEPTH_MONO;
    return DEPTH_16;
}
