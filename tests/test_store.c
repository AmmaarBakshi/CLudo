/* Settings, statistics and saves, including damaged and hostile files. */
#ifndef _WIN32
#define _GNU_SOURCE /* setenv, rmdir */
#endif
#include <stdlib.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "check.h"
#include "../src/ai.h"
#include "../src/plat.h"
#include "../src/rng.h"
#include "../src/store.h"
#include "../src/text.h"

static char home[512];

#ifdef _WIN32
static const wchar_t *wide(const char *s)
{
    static wchar_t out[700];
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out, 700);
    return out;
}
#endif

static int make_directory(const char *path)
{
#ifdef _WIN32
    return _wmkdir(wide(path));
#else
    return mkdir(path, 0700);
#endif
}

static int remove_directory(const char *path)
{
#ifdef _WIN32
    return _wrmdir(wide(path));
#else
    return rmdir(path);
#endif
}

/* A private data directory, so the player's own files are never touched. Its
 * name has letters that no single Windows code page contains together. */
static int make_home(void)
{
    char base[400] = "/tmp";
    unsigned tag;
#ifdef _WIN32
    char var[600];
    const char *temp = getenv("TEMP");
#else
    const char *temp = getenv("TMPDIR");
#endif
    if (temp && *temp)
        plat_argument(base, sizeof base, temp);
    plat_entropy(&tag, sizeof tag);
    snprintf(home, sizeof home, "%s/cludo-\xD0\x97\xD0\xBE\xD1\x8F-Jos\xC3\xA9"
             "-\xE0\xB8\x81-%08x", base, tag);
#ifdef _WIN32
    snprintf(var, sizeof var, "CLUDO_HOME=%s", home);
    return _wputenv(wide(var));
#else
    return setenv("CLUDO_HOME", home, 1);
#endif
}

static const char *path_of(const char *name)
{
    static char path[600];
    snprintf(path, sizeof path, "%s/%s", home, name);
    return path;
}

static void remove_home(void)
{
    char name[32];
    int i;
    plat_remove(path_of("config.ini"));
    plat_remove(path_of("stats.ini"));
    for (i = 0; i <= SAVE_SLOTS; i++) {
        snprintf(name, sizeof name, "save%d.sav", i);
        plat_remove(path_of(name));
    }
    CHECK_INT(remove_directory(home), 0); /* fails if a temporary file was left over */
}

static void put_file(const char *name, const char *text, size_t len)
{
    char dir[600];
    FILE *f;
    CHECK_INT(plat_data_dir(dir, sizeof dir), 0);
    f = plat_fopen(path_of(name), "wb");
    CHECK(f != NULL);
    if (!f)
        return;
    CHECK_INT(fwrite(text, 1, len, f), len);
    fclose(f);
}

static size_t get_file(const char *name, char *buf, size_t cap)
{
    FILE *f = plat_fopen(path_of(name), "rb");
    size_t n;
    if (!f)
        return 0;
    n = fread(buf, 1, cap - 1, f);
    buf[n] = '\0';
    fclose(f);
    return n;
}

static void put_text(const char *name, const char *text)
{
    put_file(name, text, strlen(text));
}

static int same_rules(const LudoRules *a, const LudoRules *b)
{
    return memcmp(a, b, sizeof *a) == 0;
}

/* ---- settings --------------------------------------------------------- */

static void missing_config_gives_defaults(void)
{
    LudoRules classic;
    Config c;
    config_load(&c);
    ludo_rules_classic(&classic);
    CHECK(c.name[0] != '\0');
    CHECK_INT(c.theme, 0);
    CHECK_INT(c.speed, 1);
    CHECK_INT(c.sound, 1);
    CHECK_INT(c.ascii, 0);
    CHECK_INT(c.auto_roll, 0);
    CHECK_INT(c.auto_move, 1);
    CHECK_INT(c.hints, 1);
    CHECK_INT(c.turn_secs, 30);
    CHECK_STR(c.last_address, "");
    CHECK(same_rules(&c.rules, &classic));
}

static void config_round_trip(void)
{
    Config c, d;
    config_defaults(&c);
    text_copy(c.name, sizeof c.name, "Zo\xC3\xAB = 7 #1");
    text_copy(c.last_address, sizeof c.last_address, "192.168.1.20:7777");
    c.theme = 2;
    c.speed = 3;
    c.sound = 0;
    c.ascii = 1;
    c.auto_roll = 1;
    c.auto_move = 0;
    c.hints = 0;
    c.turn_secs = 0;
    ludo_rules_quick(&c.rules);
    CHECK_INT(config_save(&c), 0);
    config_load(&d);
    CHECK_STR(d.name, c.name);
    CHECK_STR(d.last_address, c.last_address);
    CHECK_INT(d.theme, 2);
    CHECK_INT(d.speed, 3);
    CHECK_INT(d.sound, 0);
    CHECK_INT(d.ascii, 1);
    CHECK_INT(d.auto_roll, 1);
    CHECK_INT(d.auto_move, 0);
    CHECK_INT(d.hints, 0);
    CHECK_INT(d.turn_secs, 0);
    CHECK(same_rules(&d.rules, &c.rules));
}

static void bad_config_values_fall_back_one_by_one(void)
{
    Config c, d;
    config_defaults(&d);
    put_text("config.ini",
             "# comment\r\n[section]\nnonsense\n=5\nfuture_option=1\n"
             "speed=4\nsound=-1\nhints=yes\nauto_move=\nturn_secs=300\n"
             "  auto_roll \t=  1  \r\ntheme=99999999999999999999\n"
             "name=Ann\x1b[31m\nrule.start_out=9\nrule.teams=1\n"
             "rule.tokens_to_win=0\nascii=1");
    config_load(&c);
    CHECK_INT(c.speed, d.speed);
    CHECK_INT(c.sound, d.sound);
    CHECK_INT(c.hints, d.hints);
    CHECK_INT(c.auto_move, d.auto_move);
    CHECK_INT(c.turn_secs, d.turn_secs);
    CHECK_INT(c.theme, d.theme);
    CHECK_INT(c.rules.start_out, d.rules.start_out);
    CHECK_INT(c.rules.tokens_to_win, d.rules.tokens_to_win);
    CHECK_INT(c.auto_roll, 1); /* good values survive bad neighbours */
    CHECK_INT(c.ascii, 1);
    CHECK_INT(c.rules.teams, 1);
    CHECK_STR(c.name, "Ann[31m");
}

static void unusable_config_files_give_defaults(void)
{
    static char big[20000];
    Config c;
    config_load(&c);

    memset(big, 'x', sizeof big);
    memcpy(big, "speed=3\n", 8);
    put_file("config.ini", big, sizeof big); /* far too large */
    config_load(&c);
    CHECK_INT(c.speed, 1);

    put_file("config.ini", "speed=3\n\0\0\0\0", 12); /* binary */
    config_load(&c);
    CHECK_INT(c.speed, 1);

    put_text("config.ini", "name=\x1b\x07  \nspeed=2"); /* nothing left */
    config_load(&c);
    CHECK(c.name[0] != '\0');
    CHECK_INT(c.speed, 2);
}

static void hostile_names_cannot_add_lines(void)
{
    Config c;
    config_defaults(&c);
    text_copy(c.name, sizeof c.name, "a\nspeed=0\nb");
    CHECK_INT(config_save(&c), 0);
    config_load(&c);
    CHECK_STR(c.name, "aspeed=0b");
    CHECK_INT(c.speed, 1);
}

/* ---- statistics ------------------------------------------------------- */

static void stats_round_trip(void)
{
    Stats s, t;
    stats_load(&s);
    CHECK_INT(s.played[MODE_LAN], 0);
    CHECK_INT(s.fastest_win, 0);
    s.played[MODE_LOCAL] = 5;
    s.won[MODE_LOCAL] = 2;
    s.played[MODE_LAN] = 1000000;
    s.captures = 77;
    s.streak = 2;
    s.best_streak = 4;
    s.fastest_win = 61;
    CHECK_INT(stats_save(&s), 0);
    stats_load(&t);
    CHECK(memcmp(&s, &t, sizeof s) == 0);
}

static void impossible_stats_are_corrected(void)
{
    Stats s;
    put_text("stats.ini", "bots.played=3\nbots.won=9\nstreak=8\n"
                          "best_streak=1\nrolls=99999999999\nsixes=-4\n");
    stats_load(&s);
    CHECK_INT(s.won[MODE_BOTS], 3);
    CHECK_INT(s.best_streak, 8);
    CHECK_INT(s.rolls, 0);
    CHECK_INT(s.sixes, 0);
}

static void full_counters_can_still_be_saved(void)
{
    Stats s, t;
    memset(&s, 0, sizeof s);
    s.rolls = 4000000000u;
    s.captures = 5;
    CHECK_INT(stats_save(&s), 0);
    CHECK_INT(stats_load(&t), 0);
    CHECK_INT(t.rolls, 999999999);
    CHECK_INT(t.captures, 5);
}

/* A folder in the place of a file stands for any file we cannot read. */
static void unreadable_files_are_reported(void)
{
    Stats s;
    Config c;
    plat_remove(path_of("stats.ini"));
    plat_remove(path_of("config.ini"));
    CHECK_INT(stats_load(&s), 0);
    CHECK_INT(config_load(&c), 0);
    CHECK_INT(make_directory(path_of("stats.ini")), 0);
    CHECK_INT(make_directory(path_of("config.ini")), 0);
    CHECK_INT(stats_load(&s), -1);
    CHECK_INT(config_load(&c), -1);
    CHECK_INT(c.turn_secs, 30);
    CHECK_INT(remove_directory(path_of("stats.ini")), 0);
    CHECK_INT(remove_directory(path_of("config.ini")), 0);
}

/* ---- saves ------------------------------------------------------------ */

static void make_save(SaveGame *s, int steps, uint64_t seed)
{
    LudoRules rules;
    Rng rng;
    int i;

    memset(s, 0, sizeof *s);
    ludo_rules_classic(&rules);
    CHECK_INT(ludo_init(&s->game, &rules, 0x7, 0), 0); /* no blue */
    rng_seed(&rng, seed);
    for (i = 0; i < steps && s->game.phase != LUDO_PH_OVER; i++) {
        LudoEvent ev;
        if (s->game.phase == LUDO_PH_ROLL)
            ludo_roll(&s->game, rng_die(&rng), &ev);
        else /* refused, and tried again, while the token cannot move */
            ludo_move(&s->game, (int)rng_below(&rng, LUDO_TOKENS), &ev);
    }
    s->seat[0].kind = SEAT_LOCAL;
    text_copy(s->seat[0].name, NAME_CAP, "Ann");
    s->seat[1].kind = SEAT_BOT;
    s->seat[1].level = AI_HARD;
    text_copy(s->seat[1].name, NAME_CAP, "Bot Green");
    s->seat[2].kind = SEAT_LOCAL;
    text_copy(s->seat[2].name, NAME_CAP, "\xC3\x89mile");
    s->saved_at = 1767225600;
}

static void saves_round_trip_at_any_moment(void)
{
    SaveGame s, t;
    int i;
    for (i = 0; i < 24; i++) {
        make_save(&s, i * 23, (uint64_t)i + 1);
        CHECK_INT(save_write(i % (SAVE_SLOTS + 1), &s), 0);
        memset(&t, 0x55, sizeof t);
        CHECK_INT(save_read(i % (SAVE_SLOTS + 1), &t), 0);
        CHECK(memcmp(&s.game, &t.game, sizeof s.game) == 0);
        CHECK(memcmp(s.seat, t.seat, sizeof s.seat) == 0);
        CHECK_INT(t.saved_at, s.saved_at);
    }
}

static void slots_are_checked(void)
{
    SaveGame s, t;
    make_save(&s, 40, 3);
    CHECK_INT(save_write(-1, &s), -1);
    CHECK_INT(save_write(SAVE_SLOTS + 1, &s), -1);
    CHECK_INT(save_read(-1, &t), -1);
    CHECK_INT(save_read(SAVE_SLOTS + 1, &t), -1);
    CHECK_INT(save_delete(99), -1);
    CHECK_INT(save_write(2, &s), 0);
    CHECK_INT(save_delete(2), 0);
    CHECK_INT(save_read(2, &t), -1);
    CHECK_INT(save_delete(2), 0); /* already gone is fine */
}

static void inconsistent_saves_are_refused(void)
{
    SaveGame s, bad;
    make_save(&s, 40, 3);
    bad = s;
    bad.seat[0].kind = SEAT_REMOTE;
    CHECK_INT(save_write(1, &bad), -1);
    bad = s;
    bad.seat[3].kind = SEAT_BOT; /* nobody sits there */
    CHECK_INT(save_write(1, &bad), -1);
    bad = s;
    bad.seat[1].kind = SEAT_CLOSED;
    CHECK_INT(save_write(1, &bad), -1);
    bad = s;
    bad.game.turn = 3;
    CHECK_INT(save_write(1, &bad), -1);
    bad = s;
    bad.seat[1].level = AI_LEVELS;
    CHECK_INT(save_write(1, &bad), -1);
}

/* The same polynomial as in store.c, to forge a matching checksum. */
static unsigned long crc32_of(const char *s, size_t len)
{
    unsigned long crc = 0xFFFFFFFFul;
    size_t i;
    int bit;
    for (i = 0; i < len; i++) {
        crc ^= (unsigned char)s[i];
        for (bit = 0; bit < 8; bit++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320ul : crc >> 1;
    }
    return crc ^ 0xFFFFFFFFul;
}

/* Replace one piece of the save and give the file a valid checksum again. */
static int read_forged(const char *from, const char *to)
{
    char text[8192], forged[8400];
    char *at, *sum;
    SaveGame s, t;
    size_t n;

    make_save(&s, 40, 3);
    CHECK_INT(save_write(1, &s), 0);
    CHECK(get_file("save1.sav", text, sizeof text) > 0);
    sum = strstr(text, "checksum=");
    CHECK(sum != NULL);
    if (!sum)
        return -2;
    *sum = '\0';
    at = strstr(text, from);
    CHECK(at != NULL);
    if (!at)
        return -2;
    n = (size_t)snprintf(forged, sizeof forged, "%.*s%s%s",
                         (int)(at - text), text, to, at + strlen(from));
    snprintf(forged + n, sizeof forged - n, "checksum=%08lx\n",
             crc32_of(forged, n));
    put_text("save1.sav", forged);
    return save_read(1, &t);
}

static void forged_saves_are_still_validated(void)
{
    CHECK_INT(read_forged("format=1", "format=1"), 0);
    CHECK_INT(read_forged("format=1", "format=2"), -1);
    CHECK_INT(read_forged("format=1", "format=1\nfuture=5"), 0);
    CHECK_INT(read_forged("red.kind=2", "red.kind=3"), -1);
    CHECK_INT(read_forged("red.kind=2", "red.kind=0"), -1);
    CHECK_INT(read_forged("green.level=2", "green.level=3"), -1);
    CHECK_INT(read_forged("blue.token1=-1", "blue.token1=7"), -1);
    CHECK_INT(read_forged("blue.token1=-1", "blue.token1=200"), -1);
    CHECK_INT(read_forged("blue.token1=-1", "blue.token1=-99999"), -1);
    CHECK_INT(read_forged("blue.token1=-1\n", ""), -1);
    CHECK_INT(read_forged("turn=", "turn=9"), -1);
    CHECK_INT(read_forged("saved_at=1767225600", "saved_at=-5"), -1);
    CHECK_INT(read_forged("red.name=Ann", "red.name="), 0);
}

static void damaged_saves_are_refused(void)
{
    char text[8192], hurt[8192];
    SaveGame s, t;
    size_t n, i;
    int accepted = 0;

    make_save(&s, 40, 3);
    CHECK_INT(save_write(1, &s), 0);
    n = get_file("save1.sav", text, sizeof text);
    CHECK(n > 100);
    for (i = 0; i < n; i += 31) { /* flipped bits */
        memcpy(hurt, text, n);
        hurt[i] ^= 1;
        put_file("save1.sav", hurt, n);
        accepted += save_read(1, &t) == 0;
    }
    for (i = 0; i < n; i += 211) { /* cut short */
        put_file("save1.sav", text, i);
        accepted += save_read(1, &t) == 0;
    }
    CHECK_INT(accepted, 0);
    put_file("save1.sav", text, n);
    CHECK_INT(save_read(1, &t), 0);
}

static void finished_games_are_not_saved(void)
{
    SaveGame s;
    make_save(&s, 1000000, 5);
    CHECK_INT(s.game.phase, LUDO_PH_OVER);
    CHECK_INT(save_write(1, &s), -1);
}

int main(void)
{
    if (make_home() != 0)
        return 1;
    RUN(missing_config_gives_defaults);
    RUN(config_round_trip);
    RUN(bad_config_values_fall_back_one_by_one);
    RUN(unusable_config_files_give_defaults);
    RUN(hostile_names_cannot_add_lines);
    RUN(stats_round_trip);
    RUN(impossible_stats_are_corrected);
    RUN(full_counters_can_still_be_saved);
    RUN(unreadable_files_are_reported);
    RUN(saves_round_trip_at_any_moment);
    RUN(slots_are_checked);
    RUN(inconsistent_saves_are_refused);
    RUN(forged_saves_are_still_validated);
    RUN(damaged_saves_are_refused);
    RUN(finished_games_are_not_saved);
    RUN(remove_home);
    return CHECK_REPORT("store");
}
