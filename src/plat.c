/* plat.c - clock, entropy and file-system helpers for Windows and POSIX. */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#ifdef _WIN32
#define _CRT_RAND_S
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#else
#include <pwd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "plat.h"

uint64_t plat_now_ms(void)
{
#ifdef _WIN32
    return (uint64_t)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
#endif
}

void plat_sleep_ms(unsigned ms)
{
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
#endif
}

void plat_entropy(void *buf, size_t len)
{
    unsigned char *p = buf;
    size_t got = 0;
#ifdef _WIN32
    while (got < len) {
        unsigned int v;
        size_t n;
        if (rand_s(&v) != 0)
            break;
        n = len - got < sizeof v ? len - got : sizeof v;
        memcpy(p + got, &v, n);
        got += n;
    }
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) {
        got = fread(p, 1, len, f);
        fclose(f);
    }
#endif
    if (got < len) {
        uint64_t x = plat_now_ms() ^ ((uint64_t)time(NULL) << 20) ^
                     (uint64_t)(uintptr_t)buf;
        for (; got < len; got++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            p[got] = (unsigned char)(x >> 24);
        }
    }
}

static int make_dir(const char *path)
{
#ifdef _WIN32
    int r = _mkdir(path);
#else
    int r = mkdir(path, 0700);
#endif
    return (r == 0 || errno == EEXIST) ? 0 : -1;
}

/* mkdir -p. Modifies path temporarily but restores it. */
static int make_dirs(char *path)
{
    char *p;
    for (p = path + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char keep = *p;
            *p = '\0';
            make_dir(path); /* parents may exist but be unwritable */
            *p = keep;
        }
    }
    return make_dir(path);
}

int plat_data_dir(char *out, size_t cap)
{
    const char *env = getenv("CLUDO_HOME");
    int n;

    if (env && *env) {
        n = snprintf(out, cap, "%s", env);
    } else {
#ifdef _WIN32
        const char *base = getenv("APPDATA");
        if (!base || !*base)
            base = ".";
        n = snprintf(out, cap, "%s\\cludo", base);
#else
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        if (xdg && *xdg)
            n = snprintf(out, cap, "%s/cludo", xdg);
        else
            n = snprintf(out, cap, "%s/.local/share/cludo",
                         home && *home ? home : ".");
#endif
    }
    if (n <= 0 || (size_t)n >= cap)
        return -1;
    while (n > 1 && (out[n - 1] == '/' || out[n - 1] == '\\'))
        out[--n] = '\0';
    return make_dirs(out);
}

void plat_username(char *out, size_t cap)
{
    const char *name = NULL;
    if (!cap)
        return;
#ifdef _WIN32
    name = getenv("USERNAME");
#else
    name = getenv("USER");
    if (!name || !*name) {
        struct passwd *pw = getpwuid(getuid());
        if (pw)
            name = pw->pw_name;
    }
#endif
    if (!name || !*name)
        name = "Player";
    snprintf(out, cap, "%s", name);
}

int plat_replace_file(const char *src, const char *dst)
{
#ifdef _WIN32
    return MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING |
                                     MOVEFILE_WRITE_THROUGH) ? 0 : -1;
#else
    return rename(src, dst);
#endif
}
