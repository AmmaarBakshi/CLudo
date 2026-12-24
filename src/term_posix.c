/* term_posix.c - terminal access through termios (Linux, macOS, BSD). */
#ifndef _WIN32
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "keys.h"
#include "plat.h"
#include "term.h"
#include "text.h"

/* Save the title, alternate screen, hide cursor, no autowrap, mouse. A
 * terminal without mode 1003 (all motion) keeps 1002 (motion while a button
 * is held); 1006 selects reports that work beyond column 223. */
static const char ENTER[] =
    "\x1b[22;0t\x1b[?1049h\x1b[?25l\x1b[?7l"
    "\x1b[?1000h\x1b[?1002h\x1b[?1003h\x1b[?1006h\x1b[0m\x1b[2J\x1b[H";
static const char LEAVE[] =
    "\x1b[?1006l\x1b[?1003l\x1b[?1002l\x1b[?1000l"
    "\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l\x1b[23;0t";

/* Waits are cut into slices so that a signal arriving just before poll() is
 * noticed soon. */
#define SLICE_MS 200

static struct termios cooked, raw;
static volatile sig_atomic_t wanted;  /* between init and restore        */
static volatile sig_atomic_t active;  /* the terminal is in our mode     */
static volatile sig_atomic_t resized; /* report KEY_RESIZE               */

static KeyDecoder decoder;
static unsigned char input[1024];
static size_t input_pos, input_len;
static uint64_t last_input; /* when the newest byte arrived */
static Key stash;           /* read ahead while merging mouse motion */

static const int fatal[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGSEGV,
                            SIGBUS, SIGFPE, SIGILL, SIGABRT};
#define FATAL_COUNT (sizeof fatal / sizeof fatal[0])
static struct sigaction fatal_old[FATAL_COUNT];
static struct sigaction old_tstp, old_cont, old_winch;

/* Everything a signal handler calls below is async-signal-safe. */

static void write_all(const char *s, size_t len)
{
    while (len) {
        ssize_t n = write(STDOUT_FILENO, s, len);
        if (n > 0) {
            s += n;
            len -= (size_t)n;
        } else if (n < 0 && errno == EAGAIN) {
            struct pollfd p;
            p.fd = STDOUT_FILENO;
            p.events = POLLOUT;
            p.revents = 0;
            poll(&p, 1, SLICE_MS);
        } else if (n == 0 || errno != EINTR) {
            return; /* the terminal is gone; reading will report KEY_QUIT */
        }
    }
}

static void enter(void)
{
    tcsetattr(STDIN_FILENO, TCSADRAIN, &raw);
    write_all(ENTER, sizeof ENTER - 1);
    active = 1;
}

static void leave(void)
{
    if (!active)
        return;
    write_all(LEAVE, sizeof LEAVE - 1);
    /* Drop unread mouse reports so the shell does not see them. */
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &cooked);
    active = 0; /* last: a signal in between simply does it all again */
}

static void on_fatal(int sig)
{
    size_t i;
    leave();
    /* Whatever was installed before us (usually the default action, or a
     * sanitizer) sees the signal as soon as this handler returns. */
    for (i = 0; i < FATAL_COUNT; i++)
        if (fatal[i] == sig)
            sigaction(sig, &fatal_old[i], NULL);
    raise(sig);
}

static void on_winch(int sig)
{
    (void)sig;
    resized = 1;
}

/* Runs after fg, but also after an uncatchable SIGSTOP, when the shell has
 * changed the terminal behind our back. */
static void on_cont(int sig)
{
    int saved = errno;
    (void)sig;
    if (wanted) {
        enter();
        resized = 1; /* the screen is empty and the size may be new */
    }
    errno = saved;
}

/* Ctrl-Z: tidy up, then stop the way we would have without a handler. That
 * is a no-op when no shell could wake us again, so carry on afterwards. */
static void on_tstp(int sig)
{
    struct sigaction ours, dfl;
    sigset_t only;
    int saved = errno;

    leave();
    memset(&dfl, 0, sizeof dfl);
    dfl.sa_handler = SIG_DFL;
    sigaction(sig, &dfl, &ours);
    raise(sig);
    sigemptyset(&only);
    sigaddset(&only, sig);
    sigprocmask(SIG_UNBLOCK, &only, NULL); /* stops here */
    sigprocmask(SIG_BLOCK, &only, NULL);
    sigaction(sig, &ours, NULL);
    on_cont(sig);
    errno = saved;
}

static void handle(int sig, void (*fn)(int), struct sigaction *old)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = fn;
    sa.sa_flags = SA_RESTART;
    sigfillset(&sa.sa_mask);
    /* After "bg", touching the terminal must stop us until "fg" instead of
     * disturbing the shell. */
    sigdelset(&sa.sa_mask, SIGTTOU);
    sigaction(sig, NULL, old);
    if (old->sa_handler != SIG_IGN) /* respect nohup */
        sigaction(sig, &sa, NULL);
}

static void install_handlers(void)
{
    size_t i;
    for (i = 0; i < FATAL_COUNT; i++)
        handle(fatal[i], on_fatal, &fatal_old[i]);
    handle(SIGTSTP, on_tstp, &old_tstp);
    handle(SIGCONT, on_cont, &old_cont);
    handle(SIGWINCH, on_winch, &old_winch);
}

static void remove_handlers(void)
{
    size_t i;
    for (i = 0; i < FATAL_COUNT; i++)
        sigaction(fatal[i], &fatal_old[i], NULL);
    sigaction(SIGTSTP, &old_tstp, NULL);
    sigaction(SIGCONT, &old_cont, NULL);
    sigaction(SIGWINCH, &old_winch, NULL);
}

static void make_raw(void)
{
    raw = cooked;
    raw.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | IGNCR | INLCR | INPCK |
                               ISTRIP | IXON | PARMRK);
    raw.c_oflag &= ~(tcflag_t)OPOST;
    raw.c_cflag |= CS8;
    raw.c_lflag &= ~(tcflag_t)(ECHO | ECHONL | ICANON | IEXTEN);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    /* ISIG stays on so that Ctrl-Z suspends as usual, but Ctrl-C has to
     * arrive as a byte for KEY_QUIT. */
    raw.c_cc[VINTR] = _POSIX_VDISABLE;
    raw.c_cc[VQUIT] = _POSIX_VDISABLE;
}

int term_init(void)
{
    static int registered;
    const char *term = getenv("TERM");

    if (wanted)
        return 0;
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
        (term && strcmp(term, "dumb") == 0) ||
        tcgetattr(STDIN_FILENO, &cooked) != 0)
        return -1;
    if (!registered) {
        registered = 1;
        atexit(term_restore);
    }
    make_raw();
    memset(&decoder, 0, sizeof decoder);
    stash.type = KEY_NONE;
    input_pos = input_len = 0;
    resized = 0;
    wanted = 1;
    install_handlers();
    enter();
    return 0;
}

void term_restore(void)
{
    if (!wanted)
        return;
    wanted = 0;
    leave();
    remove_handlers();
}

void term_size(int *w, int *h)
{
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row) {
        *w = ws.ws_col;
        *h = ws.ws_row;
    } else { /* serial lines and some containers do not know */
        *w = 80;
        *h = 24;
    }
}

/* Refill the input buffer. Returns 1 on data, 0 on timeout or interruption,
 * -1 when the terminal was closed. */
static int fill_input(int wait_ms)
{
    struct pollfd p;
    ssize_t n;

    p.fd = STDIN_FILENO;
    p.events = POLLIN;
    p.revents = 0;
    if (poll(&p, 1, wait_ms) <= 0)
        return 0;
    n = read(STDIN_FILENO, input, sizeof input);
    if (n < 0)
        return errno == EINTR || errno == EAGAIN ? 0 : -1;
    if (n == 0)
        return -1;
    input_pos = 0;
    input_len = (size_t)n;
    last_input = plat_now_ms();
    return 1;
}

static int simple_key(Key *k, KeyType type)
{
    memset(k, 0, sizeof *k);
    k->type = type;
    return 1;
}

static int next_event(Key *k, int timeout_ms)
{
    uint64_t end = plat_now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);

    for (;;) {
        uint64_t now, wait;
        int patience, got;

        if (resized) {
            resized = 0;
            return simple_key(k, KEY_RESIZE);
        }
        while (input_pos < input_len)
            if (keys_feed(&decoder, input[input_pos++], k))
                return 1;

        now = plat_now_ms();
        wait = end > now ? end - now : 0;
        if (wait > SLICE_MS)
            wait = SLICE_MS;
        patience = keys_patience(&decoder);
        if (patience) {
            uint64_t due = last_input + (uint64_t)patience;
            if (due <= now)
                wait = 0;
            else if (wait > due - now)
                wait = due - now;
        }
        got = fill_input((int)wait);
        if (got < 0)
            return simple_key(k, KEY_QUIT);
        if (got > 0)
            continue;
        now = plat_now_ms();
        if (patience && now >= last_input + (uint64_t)patience &&
            keys_expire(&decoder, k))
            return 1;
        if (now >= end && !resized)
            return 0;
    }
}

int term_read_key(Key *k, int timeout_ms)
{
    if (stash.type != KEY_NONE) {
        *k = stash;
        stash.type = KEY_NONE;
        return 1;
    }
    if (!next_event(k, timeout_ms)) {
        k->type = KEY_NONE;
        return 0;
    }
    /* Moving the mouse sends more reports than there are frames. Only the
     * newest position matters, or the game would lag behind the pointer. */
    while (k->type == KEY_HOVER && next_event(&stash, 0)) {
        if (stash.type != KEY_HOVER)
            return 1;
        *k = stash;
        stash.type = KEY_NONE;
    }
    return 1;
}

void term_write(const char *s, size_t len)
{
    write_all(s, len);
}

ColorDepth term_color_depth(void)
{
    ColorDepth depth;
    if (keys_depth_override(getenv, &depth))
        return depth;
    return keys_depth_guess(getenv);
}

void term_bell(void)
{
    term_write("\a", 1);
}

void term_title(const char *title)
{
    const char *term = getenv("TERM");
    char clean[128];

    if (term && strcmp(term, "linux") == 0)
        return; /* the Linux console has no title and may print it */
    text_clean(clean, sizeof clean, title);
    term_write("\x1b]0;", 4);
    term_write(clean, strlen(clean));
    term_write("\a", 1);
}

#else
typedef int term_posix_unused; /* ISO C forbids an empty translation unit */
#endif
