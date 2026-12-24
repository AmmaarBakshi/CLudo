/* store.c - settings, statistics and saved games as small text files.
 *
 * Every file is a list of "key=value" lines. One function per file type names
 * all its fields, and the same function both writes and reads them, so the
 * two directions cannot disagree. Files are read as untrusted input: anything
 * missing, malformed or out of range is counted and leaves the field alone. */
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ai.h"
#include "plat.h"
#include "store.h"
#include "text.h"

#define FILE_CAP 8192     /* several times the largest file we write */
#define PATH_BYTES 1024
#define COUNT_MAX 999999999u
#define TIME_MAX INT64_C(253402300799) /* end of the year 9999 */
#define SAVE_FORMAT 1

typedef struct {
    char text[FILE_CAP]; /* always terminated */
    size_t len;
    int writing;
    int bad;             /* fields that could not be read or written */
} Doc;

/* ---- fields ----------------------------------------------------------- */

static void put_line(Doc *d, const char *key, const char *value)
{
    size_t room = sizeof d->text - d->len;
    int n = snprintf(d->text + d->len, room, "%s=%s\n", key, value);
    if (n < 0 || (size_t)n >= room) {
        d->text[d->len] = '\0';
        d->bad++;
    } else {
        d->len += (size_t)n;
    }
}

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* Copy the value of the first line with this key. Returns 0 if found. */
static int get_line(const Doc *d, const char *key, char *out, size_t cap)
{
    size_t klen = strlen(key);
    const char *line = d->text;

    while (*line) {
        const char *end = line + strcspn(line, "\n");
        const char *p = line;
        while (is_blank(*p))
            p++;
        if (strncmp(p, key, klen) == 0) {
            p += klen;
            while (is_blank(*p))
                p++;
            if (*p == '=') {
                const char *stop = end;
                p++;
                while (is_blank(*p))
                    p++;
                while (stop > p && is_blank(stop[-1]))
                    stop--;
                if ((size_t)(stop - p) >= cap)
                    return -1;
                memcpy(out, p, (size_t)(stop - p));
                out[stop - p] = '\0';
                return 0;
            }
        }
        line = *end ? end + 1 : end;
    }
    return -1;
}

/* Digits with an optional minus sign and nothing else. */
static int parse_number(const char *s, int64_t *out)
{
    int negative = *s == '-', digits = 0;
    int64_t v = 0;

    for (s += negative; *s >= '0' && *s <= '9'; s++) {
        if (++digits > 18) /* cannot overflow 64 bits */
            return -1;
        v = v * 10 + (*s - '0');
    }
    if (*s || !digits)
        return -1;
    *out = negative ? -v : v;
    return 0;
}

static void number(Doc *d, const char *key, int64_t *v, int64_t min,
                   int64_t max)
{
    char text[32];
    int64_t got;

    if (d->writing) {
        if (*v < min || *v > max)
            d->bad++;
        snprintf(text, sizeof text, "%lld", (long long)*v);
        put_line(d, key, text);
    } else if (get_line(d, key, text, sizeof text) == 0 &&
               parse_number(text, &got) == 0 && got >= min && got <= max) {
        *v = got;
    } else {
        d->bad++;
    }
}

static void field_u8(Doc *d, const char *key, uint8_t *v, int max)
{
    int64_t n = *v;
    number(d, key, &n, 0, max);
    *v = (uint8_t)n;
}

static void field_i8(Doc *d, const char *key, int8_t *v, int min, int max)
{
    int64_t n = *v;
    number(d, key, &n, min, max);
    *v = (int8_t)n;
}

static void field_u32(Doc *d, const char *key, uint32_t *v)
{
    int64_t n = *v;
    if (d->writing && n > COUNT_MAX)
        n = COUNT_MAX; /* a full counter stops, but saving must go on */
    number(d, key, &n, 0, COUNT_MAX);
    *v = (uint32_t)n;
}

/* Cleaned in both directions: a line break in a name must not be able to
 * add lines to the file, nor an escape sequence reach the screen. */
static void field_text(Doc *d, const char *key, char *v, size_t cap)
{
    char text[256], clean[128];

    if (d->writing) {
        text_clean(clean, cap < sizeof clean ? cap : sizeof clean, v);
        put_line(d, key, clean);
    } else if (get_line(d, key, text, sizeof text) == 0) {
        text_clean(v, cap, text);
    } else {
        d->bad++;
    }
}

/* ---- files ------------------------------------------------------------ */

static int data_path(char *out, size_t cap, const char *name)
{
    char dir[PATH_BYTES];
    int n;
    if (plat_data_dir(dir, sizeof dir) != 0)
        return -1;
    n = snprintf(out, cap, "%s/%s", dir, name);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* Another program, such as a virus scanner or a second CLudo, may hold a file
 * for a moment. */
static FILE *open_patiently(const char *path)
{
    int tries;
    for (tries = 0; tries < 10; tries++) {
        FILE *f = plat_fopen(path, "rb");
        if (f || errno == ENOENT)
            return f;
        plat_sleep_ms(20);
    }
    return NULL;
}

/* Returns -1 when the file is missing, too large or not text, and -2 when it
 * exists but cannot be read: then it must not be overwritten either. */
static int doc_read(Doc *d, const char *name)
{
    char path[PATH_BYTES + 32];
    FILE *f;
    int failed;

    memset(d, 0, sizeof *d);
    if (data_path(path, sizeof path, name) != 0)
        return -1;
    f = open_patiently(path);
    if (!f)
        return errno == ENOENT ? -1 : -2;
    d->len = fread(d->text, 1, sizeof d->text, f);
    failed = ferror(f);
    fclose(f);
    if (failed || d->len >= sizeof d->text || memchr(d->text, 0, d->len)) {
        memset(d, 0, sizeof *d);
        return failed ? -2 : -1;
    }
    return 0;
}

/* Write a new file next to the old one and swap them, so a crash or a full
 * disk leaves the old version intact. The random part of the name keeps two
 * running copies of CLudo from writing to the same temporary file. */
static int doc_write(const Doc *d, const char *name)
{
    char path[PATH_BYTES + 32], temp[PATH_BYTES + 64];
    uint32_t tag;
    size_t wrote;
    FILE *f;

    if (d->bad || data_path(path, sizeof path, name) != 0)
        return -1;
    plat_entropy(&tag, sizeof tag);
    snprintf(temp, sizeof temp, "%s.%08lx.tmp", path, (unsigned long)tag);
    f = plat_fopen(temp, "wb");
    if (!f)
        return -1;
    wrote = fwrite(d->text, 1, d->len, f);
    if (fclose(f) != 0 || wrote != d->len ||
        plat_replace_file(temp, path) != 0) {
        plat_remove(temp);
        return -1;
    }
    return 0;
}

static void doc_start(Doc *d, const char *comment)
{
    memset(d, 0, sizeof *d);
    d->writing = 1;
    d->len = (size_t)snprintf(d->text, sizeof d->text, "# %s\n", comment);
}

/* ---- settings --------------------------------------------------------- */

static void rules_fields(Doc *d, LudoRules *r)
{
    field_u8(d, "rule.release_on_one", &r->release_on_one, 1);
    field_u8(d, "rule.safe_stars", &r->safe_stars, 1);
    field_u8(d, "rule.blocks", &r->blocks, 1);
    field_u8(d, "rule.bonus_capture", &r->bonus_capture, 1);
    field_u8(d, "rule.bonus_home", &r->bonus_home, 1);
    field_u8(d, "rule.three_sixes", &r->three_sixes, 1);
    field_u8(d, "rule.capture_to_enter", &r->capture_to_enter, 1);
    field_u8(d, "rule.teams", &r->teams, 1);
    field_u8(d, "rule.tokens_to_win", &r->tokens_to_win, LUDO_TOKENS);
    field_u8(d, "rule.start_out", &r->start_out, LUDO_TOKENS);
}

static void config_fields(Doc *d, Config *c)
{
    field_text(d, "name", c->name, sizeof c->name);
    field_u8(d, "theme", &c->theme, 255); /* theme_get() clamps */
    field_u8(d, "speed", &c->speed, 3);
    field_u8(d, "sound", &c->sound, 1);
    field_u8(d, "ascii", &c->ascii, 1);
    field_u8(d, "auto_roll", &c->auto_roll, 1);
    field_u8(d, "auto_move", &c->auto_move, 1);
    field_u8(d, "hints", &c->hints, 1);
    field_u8(d, "turn_secs", &c->turn_secs, 255);
    field_text(d, "last_address", c->last_address, sizeof c->last_address);
    rules_fields(d, &c->rules);
}

void config_defaults(Config *c)
{
    char user[64];

    memset(c, 0, sizeof *c);
    plat_username(user, sizeof user);
    if (!text_clean(c->name, sizeof c->name, user))
        text_copy(c->name, sizeof c->name, "Player");
    c->speed = 1;
    c->sound = 1;
    c->auto_move = 1;
    c->hints = 1;
    c->turn_secs = 30;
    ludo_rules_classic(&c->rules);
}

int config_load(Config *c)
{
    Config defaults;
    Doc d;
    int result;

    config_defaults(c);
    defaults = *c;
    result = doc_read(&d, "config.ini");
    if (result != 0)
        return result == -2 ? -1 : 0;
    config_fields(&d, c);
    if (!c->name[0])
        text_copy(c->name, sizeof c->name, defaults.name);
    if (c->turn_secs > 0 && c->turn_secs < 5)
        c->turn_secs = defaults.turn_secs; /* nobody could play like that */
    if (!c->rules.tokens_to_win)
        c->rules.tokens_to_win = defaults.rules.tokens_to_win;
    ludo_rules_clamp(&c->rules);
    return 0;
}

int config_save(const Config *c)
{
    Config copy = *c;
    Doc d;
    doc_start(&d, "CLudo settings");
    config_fields(&d, &copy);
    return doc_write(&d, "config.ini");
}

/* ---- statistics ------------------------------------------------------- */

static void stats_fields(Doc *d, Stats *s)
{
    static const char *const mode[MODE_COUNT] = {"local", "bots", "lan"};
    char key[32];
    int i;

    for (i = 0; i < MODE_COUNT; i++) {
        snprintf(key, sizeof key, "%s.played", mode[i]);
        field_u32(d, key, &s->played[i]);
        snprintf(key, sizeof key, "%s.won", mode[i]);
        field_u32(d, key, &s->won[i]);
    }
    field_u32(d, "captures", &s->captures);
    field_u32(d, "losses", &s->losses);
    field_u32(d, "sixes", &s->sixes);
    field_u32(d, "rolls", &s->rolls);
    field_u32(d, "tokens_home", &s->tokens_home);
    field_u32(d, "streak", &s->streak);
    field_u32(d, "best_streak", &s->best_streak);
    field_u32(d, "fastest_win", &s->fastest_win);
}

int stats_load(Stats *s)
{
    Doc d;
    int i, result;

    memset(s, 0, sizeof *s);
    result = doc_read(&d, "stats.ini");
    if (result != 0)
        return result == -2 ? -1 : 0;
    stats_fields(&d, s);
    /* Edited files must not lead to a win rate above 100 %. */
    for (i = 0; i < MODE_COUNT; i++)
        if (s->won[i] > s->played[i])
            s->won[i] = s->played[i];
    if (s->best_streak < s->streak)
        s->best_streak = s->streak;
    return 0;
}

int stats_save(const Stats *s)
{
    Stats copy = *s;
    Doc d;
    doc_start(&d, "CLudo statistics");
    stats_fields(&d, &copy);
    return doc_write(&d, "stats.ini");
}

/* ---- saved games ------------------------------------------------------ */

/* CRC-32 (IEEE), bit by bit: speed does not matter for one small file. */
static uint32_t checksum(const char *s, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int bit;
    for (i = 0; i < len; i++) {
        crc ^= (unsigned char)s[i];
        for (bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void seat_fields(Doc *d, SaveGame *s, int c)
{
    static const char *const color[LUDO_SEATS] = {"red", "green", "yellow",
                                                  "blue"};
    LudoGame *g = &s->game;
    LudoSeatStats *st = &g->stats[c];
    char key[32];
    int t;

#define KEY(name) (snprintf(key, sizeof key, "%s.%s", color[c], name), key)
    field_u8(d, KEY("kind"), &s->seat[c].kind, SEAT_KINDS - 1);
    field_u8(d, KEY("level"), &s->seat[c].level, AI_LEVELS - 1);
    field_text(d, KEY("name"), s->seat[c].name, sizeof s->seat[c].name);
    field_u8(d, KEY("seated"), &g->seated[c], 1);
    for (t = 0; t < LUDO_TOKENS; t++) {
        snprintf(key, sizeof key, "%s.token%d", color[c], t + 1);
        field_i8(d, key, &g->pos[c][t], LUDO_YARD, LUDO_HOME);
    }
    field_u8(d, KEY("has_captured"), &g->has_captured[c], 1);
    field_u8(d, KEY("rank"), &g->rank[c], LUDO_SEATS);
    field_u32(d, KEY("rolls"), &st->rolls);
    field_u32(d, KEY("sixes"), &st->sixes);
    field_u32(d, KEY("captures"), &st->captures);
    field_u32(d, KEY("losses"), &st->losses);
    field_u32(d, KEY("steps"), &st->steps);
#undef KEY
}

static void save_fields(Doc *d, SaveGame *s)
{
    LudoGame *g = &s->game;
    int64_t format = SAVE_FORMAT;
    int c;

    number(d, "format", &format, SAVE_FORMAT, SAVE_FORMAT);
    number(d, "saved_at", &s->saved_at, 0, TIME_MAX);
    rules_fields(d, &g->rules);
    field_u8(d, "ranked", &g->ranked, LUDO_SEATS);
    field_u8(d, "turn", &g->turn, LUDO_SEATS - 1);
    field_u8(d, "phase", &g->phase, LUDO_PH_OVER);
    field_u8(d, "die", &g->die, 6);
    field_u8(d, "sixes", &g->sixes, 255); /* endless without three_sixes */
    field_u32(d, "turn_no", &g->turn_no);
    for (c = 0; c < LUDO_SEATS; c++)
        seat_fields(d, s, c);
}

/* The game must be possible, and exactly the colours in play must have
 * somebody at this device to play them. */
static int save_ok(const SaveGame *s)
{
    int c;
    /* There is nothing left to play in a finished game. */
    if (!ludo_valid(&s->game) || s->game.phase == LUDO_PH_OVER)
        return 0;
    for (c = 0; c < LUDO_SEATS; c++) {
        int kind = s->seat[c].kind;
        int playing = kind == SEAT_LOCAL || kind == SEAT_BOT;
        if (kind != SEAT_CLOSED && !playing)
            return 0;
        if (playing != (s->game.seated[c] != 0))
            return 0;
    }
    return 1;
}

static int slot_name(int slot, char *out, size_t cap)
{
    if (slot < 0 || slot > SAVE_SLOTS)
        return -1;
    snprintf(out, cap, "save%d.sav", slot);
    return 0;
}

int save_write(int slot, const SaveGame *s)
{
    SaveGame copy = *s;
    char name[32], sum[16];
    Doc d;

    if (slot_name(slot, name, sizeof name) != 0 || !save_ok(s))
        return -1;
    doc_start(&d, "CLudo saved game - do not edit, the checksum would fail");
    save_fields(&d, &copy);
    snprintf(sum, sizeof sum, "%08lx",
             (unsigned long)checksum(d.text, d.len));
    put_line(&d, "checksum", sum);
    return doc_write(&d, name);
}

/* The checksum is the last line and covers everything before it. */
static int checksum_ok(const Doc *d)
{
    static const char key[] = "checksum=";
    char want[32];
    size_t at = sizeof key - 1 + 8 + 1; /* length of that line */

    if (d->len <= at)
        return 0;
    at = d->len - at;
    snprintf(want, sizeof want, "%s%08lx\n", key,
             (unsigned long)checksum(d->text, at));
    return d->text[at - 1] == '\n' && strcmp(d->text + at, want) == 0;
}

int save_read(int slot, SaveGame *s)
{
    SaveGame got;
    char name[32];
    Doc d;
    int c;

    if (slot_name(slot, name, sizeof name) != 0 || doc_read(&d, name) != 0 ||
        !checksum_ok(&d))
        return -1;
    memset(&got, 0, sizeof got);
    save_fields(&d, &got);
    if (d.bad || !save_ok(&got))
        return -1;
    for (c = 0; c < LUDO_SEATS; c++)
        if (got.game.seated[c] && !got.seat[c].name[0])
            text_copy(got.seat[c].name, sizeof got.seat[c].name,
                      ludo_color_name[c]);
    *s = got;
    return 0;
}

int save_delete(int slot)
{
    char name[32], path[PATH_BYTES + 32];

    if (slot_name(slot, name, sizeof name) != 0 ||
        data_path(path, sizeof path, name) != 0)
        return -1;
    if (plat_remove(path) == 0 || errno == ENOENT)
        return 0;
    return -1;
}
