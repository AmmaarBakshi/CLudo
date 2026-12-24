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

#ifdef _WIN32
#define WIDE_PATH 1024

/* An empty string when it does not fit; no file has that name. */
static const wchar_t *widen(const char *s, wchar_t out[WIDE_PATH])
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, WIDE_PATH))
        out[0] = L'\0';
    return out;
}

static int narrow(char *out, size_t cap, const wchar_t *s)
{
    if (WideCharToMultiByte(CP_UTF8, 0, s, -1, out, (int)cap, NULL, NULL))
        return 0;
    out[0] = '\0';
    return -1;
}
#endif

/* An environment variable as UTF-8. Returns 0, or -1 if it is not set, empty
 * or too long. */
static int environment(char *out, size_t cap, const char *name)
{
#ifdef _WIN32
    wchar_t wide[WIDE_PATH];
    const wchar_t *value = _wgetenv(widen(name, wide));
    return value && *value ? narrow(out, cap, value) : -1;
#else
    const char *value = getenv(name);
    if (!value || !*value || strlen(value) >= cap)
        return -1;
    strcpy(out, value);
    return 0;
#endif
}

FILE *plat_fopen(const char *path, const char *mode)
{
#ifdef _WIN32
    wchar_t wide[WIDE_PATH], how[8];
    size_t i;
    for (i = 0; mode[i] && i < 7; i++)
        how[i] = (wchar_t)mode[i];
    how[i] = L'\0';
    return _wfopen(widen(path, wide), how);
#else
    return fopen(path, mode);
#endif
}

int plat_remove(const char *path)
{
#ifdef _WIN32
    wchar_t wide[WIDE_PATH];
    return _wremove(widen(path, wide));
#else
    return remove(path);
#endif
}

void plat_argument(char *out, size_t cap, const char *arg)
{
#ifdef _WIN32
    wchar_t wide[WIDE_PATH];
    if (MultiByteToWideChar(CP_ACP, 0, arg, -1, wide, WIDE_PATH) &&
        narrow(out, cap, wide) == 0)
        return;
#endif
    snprintf(out, cap, "%s", arg);
}

static int make_dir(const char *path)
{
#ifdef _WIN32
    wchar_t wide[WIDE_PATH];
    int r = _wmkdir(widen(path, wide));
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
    char base[1024];
    int n;

    if (environment(base, sizeof base, "CLUDO_HOME") == 0)
        n = snprintf(out, cap, "%s", base);
#ifdef _WIN32
    else if (environment(base, sizeof base, "APPDATA") == 0)
        n = snprintf(out, cap, "%s\\cludo", base);
#else
    else if (environment(base, sizeof base, "XDG_DATA_HOME") == 0)
        n = snprintf(out, cap, "%s/cludo", base);
    else if (environment(base, sizeof base, "HOME") == 0)
        n = snprintf(out, cap, "%s/.local/share/cludo", base);
#endif
    else
        n = snprintf(out, cap, "cludo-data");
    if (n <= 0 || (size_t)n >= cap)
        return -1;
    while (n > 1 && (out[n - 1] == '/' || out[n - 1] == '\\'))
        out[--n] = '\0';
    return make_dirs(out);
}

void plat_username(char *out, size_t cap)
{
#ifdef _WIN32
    if (environment(out, cap, "USERNAME") == 0)
        return;
#else
    const struct passwd *pw;
    if (environment(out, cap, "USER") == 0)
        return;
    pw = getpwuid(getuid());
    if (pw && pw->pw_name && *pw->pw_name) {
        snprintf(out, cap, "%s", pw->pw_name);
        return;
    }
#endif
    snprintf(out, cap, "Player");
}

int plat_replace_file(const char *src, const char *dst)
{
#ifdef _WIN32
    wchar_t from[WIDE_PATH], to[WIDE_PATH];
    return MoveFileExW(widen(src, from), widen(dst, to),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)
               ? 0 : -1;
#else
    return rename(src, dst);
#endif
}
