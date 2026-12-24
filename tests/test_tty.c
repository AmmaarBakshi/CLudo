/* The terminal layer and the tty driver, tested against each other.
 *
 * This program runs itself again inside a pseudo terminal. The copy (see
 * child_main) uses term.h like the game does and prints every key it decodes,
 * while the original types, clicks, resizes and looks at the screen. */
#include "tty.c"

#include "check.h"
#include "../src/term.h"

static const char *self; /* path of this program */

/* ---- the program inside the terminal ---------------------------------- */

static char log_text[256];

static void log_key(const Key *k)
{
    static const char *const names[] = {
        "none", "char", "enter", "esc", "tab", "backtab", "backspace",
        "delete", "up", "down", "left", "right", "home", "end", "pgup",
        "pgdn", "click", "hover", "wheelup", "wheeldown", "resize", "quit"
    };
    size_t n = strlen(log_text);

    if (n + 32 > sizeof log_text)
        return;
    log_text[n++] = ' ';
    if (k->type == KEY_CHAR) {
        n += (size_t)utf8_encode(k->ch, log_text + n);
        log_text[n] = '\0';
    } else if (k->type >= KEY_CLICK && k->type <= KEY_WHEEL_DOWN) {
        snprintf(log_text + n, 32, "%s@%d,%d", names[k->type], k->x, k->y);
    } else {
        snprintf(log_text + n, 32, "%s", names[k->type]);
    }
}

static void child_draw(void)
{
    const char *var = getenv("TTY_TEST");
    char s[1024];
    int w, h, n;

    term_size(&w, &h);
    n = snprintf(s, sizeof s,
                 "\x1b[0m\x1b[2J\x1b[Hsize %dx%d depth %d var %s"
                 "\x1b[2;1H\x1b[38;2;10;200;30;48;2;1;2;3mGREEN"
                 "\x1b[0m \x1b[1;4;38;2;255;0;0mBOLD\x1b[0m"
                 "\x1b[3;3H\xE2\x99\x9F\xE2\x96\x88\xE2\x98\x85"
                 "\x1b[4;1Hlog:%s."
                 "\x1b[%d;%dHZ", /* the last cell: must not scroll */
                 w, h, (int)term_color_depth(), var ? var : "-", log_text, h,
                 w);
    term_write(s, (size_t)n);
}

static void crash(void)
{
#ifdef _WIN32
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, NULL);
#else
    raise(SIGBUS);
#endif
}

#ifdef _WIN32
static void inject_key(int down, WORD vk, WCHAR ch, DWORD mods, WORD repeat)
{
    INPUT_RECORD r;
    DWORD n;
    memset(&r, 0, sizeof r);
    r.EventType = KEY_EVENT;
    r.Event.KeyEvent.bKeyDown = down;
    r.Event.KeyEvent.wRepeatCount = repeat;
    r.Event.KeyEvent.wVirtualKeyCode = vk;
    r.Event.KeyEvent.uChar.UnicodeChar = ch;
    r.Event.KeyEvent.dwControlKeyState = mods;
    WriteConsoleInputW(GetStdHandle(STD_INPUT_HANDLE), &r, 1, &n);
}

static void inject_mouse(DWORD state, DWORD flags)
{
    INPUT_RECORD r;
    DWORD n;
    memset(&r, 0, sizeof r);
    r.EventType = MOUSE_EVENT;
    r.Event.MouseEvent.dwMousePosition.X = 4;
    r.Event.MouseEvent.dwMousePosition.Y = 2;
    r.Event.MouseEvent.dwButtonState = state;
    r.Event.MouseEvent.dwEventFlags = flags;
    WriteConsoleInputW(GetStdHandle(STD_INPUT_HANDLE), &r, 1, &n);
}

/* Records a pseudo terminal cannot be made to send. */
static void inject_records(void)
{
    const DWORD altgr = RIGHT_ALT_PRESSED | LEFT_CTRL_PRESSED;
    inject_key(1, 0, 0xDFB2, 0, 1);                    /* half: ignored   */
    inject_key(1, 'Q', L'@', altgr, 1);
    inject_key(0, 'Q', L'@', altgr, 1);                /* key-up          */
    inject_key(1, 'Q', L'q', LEFT_ALT_PRESSED, 1);     /* Alt+Q: ignored  */
    inject_key(1, 'X', L'x', 0, 3);                    /* held down       */
    inject_key(1, 0, 0xD83C, 0, 1);                    /* U+1F3B2 halves  */
    inject_key(0, 0, 0xD83C, 0, 1);
    inject_key(1, 0, 0xDFB2, 0, 1);
    inject_key(0, VK_MENU, 0x20AC, 0, 1);              /* Alt+numpad code */
    inject_key(1, VK_NUMPAD5, L'5', NUMLOCK_ON, 1);
    inject_key(1, VK_HOME, 0, 0, 1);                   /* keypad, no Num  */
    inject_key(1, VK_TAB, L'\t', SHIFT_PRESSED, 1);
    inject_mouse(FROM_LEFT_1ST_BUTTON_PRESSED, 0);
    inject_mouse(0, 0);
    inject_mouse(FROM_LEFT_1ST_BUTTON_PRESSED, DOUBLE_CLICK);
    inject_mouse(FROM_LEFT_1ST_BUTTON_PRESSED | RIGHTMOST_BUTTON_PRESSED, 0);
    inject_mouse((DWORD)(60 << 16), MOUSE_WHEELED);    /* half a notch    */
    inject_mouse((DWORD)(60 << 16), MOUSE_WHEELED);
}

/* Is everything as before after leaving full-screen mode? */
static int modes_restored(void)
{
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD in0 = 1, out0 = 1, in1 = 2, out1 = 2;
    UINT cp0, cp1;

    SetConsoleCP(850);
    SetConsoleOutputCP(850);
    cp0 = GetConsoleCP() + GetConsoleOutputCP();
    GetConsoleMode(in, &in0);
    GetConsoleMode(out, &out0);
    if (term_init() != 0)
        return 0;
    term_restore();
    GetConsoleMode(in, &in1);
    GetConsoleMode(out, &out1);
    cp1 = GetConsoleCP() + GetConsoleOutputCP();
    return in0 == in1 && out0 == out1 && cp0 == cp1;
}
#else
static void inject_records(void)
{
}

static int modes_restored(void)
{
    struct termios a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    tcgetattr(0, &a);
    if (term_init() != 0)
        return 0;
    term_restore();
    tcgetattr(0, &b);
    return memcmp(&a, &b, sizeof a) == 0;
}
#endif

static int child_main(void)
{
    if (term_init() != 0) {
        puts("refused");
        return 3;
    }
    term_title("CLudo \x1b test");
    for (;;) {
        Key k;
        child_draw();
        while (!term_read_key(&k, 50)) {
        }
        if (k.type == KEY_QUIT)
            return 9; /* without term_restore: atexit has to do it */
        log_key(&k);
        if (k.type != KEY_CHAR)
            continue;
        switch (k.ch) {
        case 'c': log_text[0] = '\0'; break;
        case 'b': term_bell(); break;
        case 'i': log_text[0] = '\0'; inject_records(); break;
        case 'q': term_restore(); puts("bye"); return 7;
        case 'A': abort();
        case 'C': crash(); break;
        default: break;
        }
    }
}

/* ---- the emulator alone ----------------------------------------------- */

static void feed(Tty *t, const char *output)
{
    tty_feed(t, output, strlen(output));
}

static Tty *screen(int w, int h, const char *output)
{
    Tty *t = tty_new(w, h);
    if (!t)
        exit(1);
    feed(t, output);
    return t;
}

static void emulator_moves_and_erases(void)
{
    Tty *t = screen(10, 4, "one\r\ntwo\x1b[4;8Hend\x1b[1;2H\x1b[K");
    CHECK_STR(tty_line(t, 0), "o");
    CHECK_STR(tty_line(t, 1), "two");
    CHECK_STR(tty_line(t, 3), "       end");
    CHECK_STR(tty_line(t, 4), "");
    feed(t, "\x1b[2J\x1b[2;3Habcdef\x1b[3D\x1b[2P\x1b[1@");
    CHECK_STR(tty_line(t, 1), "  abc f");
    feed(t, "\x1b[H\x1b[2B\x1b[3Cx\x1b[A\x1b[Gy\x1b[3Xz");
    CHECK_STR(tty_line(t, 1), "yz  c f");
    CHECK_STR(tty_line(t, 2), "   x");
    tty_free(t);
}

static void emulator_wraps_and_scrolls(void)
{
    Tty *t = screen(4, 3, "abcdef\r\n2\r\n3");
    CHECK_STR(tty_line(t, 0), "ef");
    CHECK_STR(tty_line(t, 2), "3");
    tty_free(t);

    t = screen(4, 2, "\x1b[?7lab\x1b[2;1H12345"); /* no autowrap */
    CHECK_STR(tty_line(t, 0), "ab");
    CHECK_STR(tty_line(t, 1), "1235");
    tty_free(t);

    t = screen(4, 4, "a\r\nb\r\nc\r\nd\x1b[2;3r\x1b[3;1H\nx"); /* region */
    CHECK_STR(tty_line(t, 0), "a");
    CHECK_STR(tty_line(t, 1), "c");
    CHECK_STR(tty_line(t, 2), "x");
    CHECK_STR(tty_line(t, 3), "d");
    tty_free(t);
}

static void emulator_colours(void)
{
    Tty *t = screen(20, 2, "\x1b[38;2;1;2;3;48;5;196;1mA\x1b[7mB\x1b[0;91mC"
                           "\x1b[m\x1b[38:2::9:8:7mD\x1b[4:3;38;5;244mE"
                           "\x1b[48;2;5;5;5m\x1b[K");
    CHECK_INT(tty_cell(t, 0, 0)->fg, 0x010203);
    CHECK_INT(tty_cell(t, 0, 0)->bg, 0xFF0000);
    CHECK_INT(tty_cell(t, 0, 0)->attr, TTY_BOLD);
    CHECK_INT(tty_cell(t, 1, 0)->fg, 0xFF0000); /* inverse */
    CHECK_INT(tty_cell(t, 1, 0)->bg, 0x010203);
    CHECK_INT(tty_cell(t, 2, 0)->fg, 0xE74856);
    CHECK_INT(tty_cell(t, 2, 0)->attr, 0);
    CHECK_INT(tty_cell(t, 3, 0)->fg, 0x090807);
    CHECK_INT(tty_cell(t, 4, 0)->fg, 0x808080);
    CHECK_INT(tty_cell(t, 4, 0)->attr, TTY_UNDERLINE);
    CHECK_INT(tty_cell(t, 9, 0)->bg, 0x050505); /* erased in colour */
    CHECK(tty_cell(t, 20, 0) == NULL);
    tty_free(t);
}

static void emulator_ignores_the_unknown(void)
{
    Tty *t = screen(12, 1, "\x1b[>1u\x1b[5 q\x1b(B\x1b[!p\x1bPxyz\x1b\\"
                           "\x1b]2;hey\x1b\\\x1b[99zok\xFFx\a\x1b[?9999h");
    CHECK_STR(tty_line(t, 0), "ok\xEF\xBF\xBDx");
    CHECK_STR(tty_title(t), "hey");
    CHECK_INT(tty_bells(t), 1);
    tty_free(t);
}

static void emulator_wide_and_split_characters(void)
{
    int x, y;
    Tty *t = screen(10, 1, "\xE4\xBD\xA0\xE2");
    feed(t, "\x99");
    feed(t, "\x9F!");
    CHECK_STR(tty_line(t, 0), "\xE4\xBD\xA0\xE2\x99\x9F!");
    CHECK(tty_find(t, "!", &x, &y));
    CHECK_INT(x, 3);
    CHECK_INT(y, 0);
    tty_free(t);
}

static void emulator_dumps(void)
{
    static const char want[] = "\x1b[0;1;38;2;1;2;3;48;2;4;5;6mh"
                               "\x1b[0;1;38;2;1;2;3;48;2;4;5;6mi"
                               "\x1b[0;38;2;204;204;204;48;2;12;12;12m "
                               "\x1b[0m\n";
    Tty *t = screen(3, 2, "\x1b[1;38;2;1;2;3;48;2;4;5;6mhi");
    char *plain = tty_dump(t, 0), *colour = tty_dump(t, 1);
    CHECK_STR(plain ? plain : "", "hi\n\n");
    CHECK(colour && strncmp(colour, want, sizeof want - 1) == 0);
    free(plain);
    free(colour);
    tty_free(t);
}

static void emulator_survives_noise(void)
{
    static const char alphabet[] = "\x1b\x1b[[]0123456789;:?mHJKLMPSTXrbdhl@"
                                   "P\\\a\n\xE2\x99\xF0 ";
    Tty *t = tty_new(7, 5);
    uint32_t x = 2463534242u;
    int i;
    CHECK(t != NULL);
    for (i = 0; t && i < 300000; i++) {
        char b;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        b = x & 0x100000 ? alphabet[x % (sizeof alphabet - 1)] : (char)x;
        tty_feed(t, &b, 1);
        if (i % 1000 == 0)
            tty_set_size(t, 1 + (int)(x % 9), 1 + (int)(x / 9 % 6));
    }
    if (t)
        tty_free(t);
}

/* ---- the terminal layer ----------------------------------------------- */

static Tty *start_child(int w, int h)
{
    const char *argv[] = {self, "child", NULL};
    const char *env[] = {"TTY_TEST=a b", NULL};
    Tty *t = tty_start(argv, env, w, h);
    argv[0] = self;
    CHECK(tty_wait_text(t, "log:.", 5000));
    return t;
}

/* Send bytes and expect exactly these events. */
static void expect(Tty *t, const char *send, const char *events)
{
    char want[256];
    int ok;
    tty_send(t, "c");
    ok = tty_wait_text(t, "log:.", 2000);
    tty_send(t, send);
    snprintf(want, sizeof want, "log: %s.", events);
    ok = ok && tty_wait_text(t, want, 2000);
    CHECK(ok);
    if (!ok)
        printf("    wanted \"%s\", got \"%s\"\n", want, tty_line(t, 3));
}

static void screen_is_set_up_and_restored(void)
{
    Tty *t = start_child(80, 24);
    const TtyCell *c;

    CHECK_STR(tty_line(t, 0), "size 80x24 depth 3 var a b");
    CHECK_INT(tty_alt_screen(t), 1);
    CHECK_INT(tty_cursor(t, NULL, NULL), 0);
    CHECK_STR(tty_title(t), "CLudo test");
    c = tty_cell(t, 0, 1);
    CHECK(c && c->ch == 'G' && c->fg == 0x0AC81E && c->bg == 0x010203);
    c = tty_cell(t, 6, 1);
    CHECK(c && c->ch == 'B' && c->fg == 0xFF0000 &&
          c->attr == (TTY_BOLD | TTY_UNDERLINE));
    CHECK_STR(tty_line(t, 2), "  \xE2\x99\x9F\xE2\x96\x88\xE2\x98\x85");
    c = tty_cell(t, 79, 23);
    CHECK(c && c->ch == 'Z');

    tty_send(t, "b");
    CHECK(tty_wait_text(t, "log: b.", 2000));
    CHECK_INT(tty_bells(t), 1);
    tty_send(t, "q");
    CHECK_INT(tty_wait_exit(t, 3000), 7);
    CHECK_INT(tty_alt_screen(t), 0);
    CHECK_INT(tty_cursor(t, NULL, NULL), 1);
    CHECK(tty_find(t, "bye", NULL, NULL));
    CHECK(!tty_find(t, "GREEN", NULL, NULL));
    tty_close(t);
}

static void keys_arrive(void)
{
    Tty *t = start_child(100, 20);
    expect(t, TTY_UP TTY_DOWN TTY_LEFT TTY_RIGHT, "up down left right");
    expect(t, TTY_HOME TTY_END TTY_PGUP TTY_PGDN TTY_DELETE,
           "home end pgup pgdn delete");
    expect(t, TTY_ENTER TTY_TAB TTY_BACKTAB TTY_BACKSPACE " x7",
           "enter tab backtab backspace   x 7");
    expect(t, "\x1b[1;5A\x1b[1;2D", "up left"); /* with Ctrl and Shift */
    expect(t, "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x8E\xB2",
           "\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x8E\xB2");
    expect(t, TTY_ESC, "esc");
    tty_send(t, TTY_CTRL_C);
    CHECK_INT(tty_wait_exit(t, 3000), 9);
    CHECK_INT(tty_alt_screen(t), 0); /* restored by atexit */
    CHECK_INT(tty_cursor(t, NULL, NULL), 1);
    tty_close(t);
}

static void mouse_arrives(void)
{
    Tty *t = start_child(80, 24);
    int x = 0, y = 0;
    tty_send(t, "c");
    CHECK(tty_wait_text(t, "log:.", 2000));
    tty_click(t, 5, 7);
    CHECK(tty_wait_text(t, "click@5,7", 2000));
    tty_click(t, 79, 23);
    CHECK(tty_wait_text(t, "click@79,23", 2000));
    CHECK(tty_find(t, "BOLD", &x, &y));
    CHECK_INT(x, 6);
    CHECK_INT(y, 1);
    CHECK(tty_click_text(t, "BOLD"));
    CHECK(tty_wait_text(t, "click@8,1", 2000));
    tty_hover(t, 11, 12);
    CHECK(tty_wait_text(t, "hover@11,12", 2000));
    tty_wheel(t, 3, 4, 1);
    CHECK(tty_wait_text(t, "wheelup@3,4", 2000));
    tty_wheel(t, 3, 4, 0);
    CHECK(tty_wait_text(t, "wheeldown@3,4", 2000));
    CHECK(!tty_click_text(t, "no such text"));
    tty_close(t);
}

static void resizing_is_reported(void)
{
    Tty *t = start_child(80, 24);
    tty_resize(t, 101, 31);
    CHECK(tty_wait_text(t, "size 101x31", 3000));
    CHECK(tty_wait_text(t, "resize", 1000));
    CHECK_INT(tty_width(t), 101);
    CHECK(tty_wait_quiet(t, 100, 2000));
    CHECK(tty_cell(t, 100, 30) && tty_cell(t, 100, 30)->ch == 'Z');
    tty_resize(t, 40, 12);
    CHECK(tty_wait_text(t, "size 40x12", 3000));
    tty_close(t);
}

static void crashes_restore_the_screen(void)
{
    static const char *const how[] = {"A", "C"};
    int i;
    for (i = 0; i < 2; i++) {
        Tty *t = start_child(80, 24);
        int code;
        tty_send(t, how[i]);
        code = tty_wait_exit(t, 5000);
        CHECK(code != -1 && code != 0);
        CHECK_INT(tty_alt_screen(t), 0);
        CHECK_INT(tty_cursor(t, NULL, NULL), 1);
        tty_close(t);
    }
}

static void modes_are_restored(void)
{
    const char *argv[] = {self, "modes", NULL};
    Tty *t;
    argv[0] = self;
    t = tty_start(argv, NULL, 80, 24);
    CHECK_INT(tty_wait_exit(t, 5000), 0);
    tty_close(t);
}

static void pipes_are_refused(void)
{
    char command[1100], line[64] = "";
    FILE *p;
    snprintf(command, sizeof command, "\"%s\" child", self);
#ifdef _WIN32
    p = _popen(command, "r");
#else
    p = popen(command, "r");
#endif
    CHECK(p != NULL);
    if (!p)
        return;
    CHECK(fgets(line, sizeof line, p) != NULL);
    line[strcspn(line, "\r\n")] = '\0';
    CHECK_STR(line, "refused");
#ifdef _WIN32
    _pclose(p);
#else
    pclose(p);
#endif
}

/* ---- the driver ------------------------------------------------------- */

static void environment_can_be_changed(void)
{
    const char *argv[] = {self, "child", NULL};
    const char *env[] = {"TTY_TEST=1=2", "CLUDO_COLOR=16", "PATH", NULL};
    Tty *t;
    argv[0] = self;
    t = tty_start(argv, env, 80, 24);
    CHECK(tty_wait_text(t, "depth 1 var 1=2", 5000));
    tty_close(t);
}

static void arguments_arrive_unchanged(void)
{
    const char *argv[] = {self, "args", "a b", "c\"d", "e\\", "", "\\\"", NULL};
    Tty *t;
    argv[0] = self;
    t = tty_start(argv, NULL, 80, 24);
    CHECK(tty_wait_text(t, "[a b][c\"d][e\\][][\\\"]", 5000));
    tty_close(t);
}

static void two_terminals_at_once(void)
{
    Tty *a = start_child(60, 10), *b = start_child(70, 12);
    expect(a, "1", "1");
    expect(b, "2", "2");
    expect(a, "3", "3");
    CHECK_INT(tty_exit_code(a), -1);
    tty_send(a, "q");
    CHECK_INT(tty_wait_exit(a, 3000), 7);
    CHECK_INT(tty_pump(b, 10), 1);
    tty_close(a);
    tty_close(b); /* still running: is killed */
}

static void waits_time_out(void)
{
    Tty *t = start_child(60, 10);
    uint64_t start = plat_now_ms();
    CHECK(!tty_wait_text(t, "never shown", 150));
    CHECK_INT(tty_wait_exit(t, 50), -1);
    CHECK(tty_wait_gone(t, "never shown", 50));
    CHECK(plat_now_ms() - start >= 180);
    tty_close(t);
}

static void missing_program_is_reported(void)
{
    const char *argv[] = {"./no-such-program-here", NULL};
    Tty *t = tty_start(argv, NULL, 80, 24);
    CHECK(!t || tty_wait_exit(t, 3000) == 127); /* POSIX finds out later */
    CHECK(!tty_wait_text(NULL, "x", 10));
    CHECK_STR(tty_line(NULL, 0), "");
    tty_send(NULL, "x");
    tty_close(t);
    tty_close(NULL);
}

/* ---- platform specials ------------------------------------------------ */

#ifdef _WIN32
static void console_records_are_translated(void)
{
    Tty *t = start_child(140, 24);
    tty_send(t, "i");
    CHECK(tty_wait_text(t, "log: @ x x x \xF0\x9F\x8E\xB2 \xE2\x82\xAC 5 home "
                           "backtab click@4,2 click@4,2 wheelup@4,2.", 3000));
    tty_close(t);
}
#else
static void signals_restore_the_screen(void)
{
    static const int signals[] = {SIGTERM, SIGHUP, SIGINT};
    size_t i;
    for (i = 0; i < sizeof signals / sizeof signals[0]; i++) {
        Tty *t = start_child(80, 24);
        if (t)
            kill(t->pid, signals[i]);
        CHECK_INT(tty_wait_exit(t, 3000), 128 + signals[i]);
        CHECK_INT(tty_alt_screen(t), 0);
        CHECK_INT(tty_cursor(t, NULL, NULL), 1);
        tty_close(t);
    }
}

static int line_editing(const Tty *t)
{
    struct termios io;
    return t && tcgetattr(t->fd, &io) == 0 && (io.c_lflag & ICANON) &&
           (io.c_lflag & ECHO) && (io.c_oflag & OPOST);
}

/* Wait for our child to stop. The terminal is ours again afterwards. */
static int wait_for_stop(pid_t child)
{
    int status;
    pid_t got;
    do {
        got = waitpid(child, &status, WUNTRACED);
    } while (got < 0 && errno == EINTR);
    tcsetpgrp(0, getpgrp());
    return got == child && WIFSTOPPED(status);
}

/* What a shell does for Ctrl-Z, bg and fg. The real ones differ: the sh of
 * macOS does not notice stopped jobs in a script. */
static int shell_main(void)
{
    char line[8];
    int status;
    pid_t child;
    signal(SIGTTOU, SIG_IGN); /* we take the terminal while in background */
    child = fork();
    if (child == 0) {
        setpgid(0, 0);
        tcsetpgrp(0, getpid());
        signal(SIGTTOU, SIG_DFL);
        execl(self, self, "child", (char *)NULL);
        _exit(127);
    }
    setpgid(child, child);
    tcsetpgrp(0, child);
    if (!wait_for_stop(child))
        return 1;
    kill(-child, SIGCONT); /* bg: it must stop again, not draw over us */
    if (!wait_for_stop(child))
        return 1;
    puts("stopped");
    if (!fgets(line, sizeof line, stdin))
        return 1;
    tcsetpgrp(0, child); /* fg */
    kill(-child, SIGCONT);
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    tcsetpgrp(0, getpgrp());
    puts("finished");
    return 0;
}

static void suspending_and_resuming(void)
{
    const char *argv[] = {self, "shell", NULL};
    Tty *t = tty_start(argv, NULL, 80, 24);
    CHECK(tty_wait_text(t, "log:.", 5000));
    CHECK(!line_editing(t));
    tty_send(t, "\x1a");
    CHECK(tty_wait_text(t, "stopped", 3000));
    CHECK_INT(tty_alt_screen(t), 0);
    CHECK_INT(tty_cursor(t, NULL, NULL), 1);
    CHECK(line_editing(t));
    tty_send(t, "\n");
    CHECK(tty_wait_text(t, "log: resize", 3000)); /* asks for a repaint */
    CHECK_INT(tty_alt_screen(t), 1);
    CHECK_INT(tty_cursor(t, NULL, NULL), 0);
    CHECK(!line_editing(t));
    tty_send(t, "q");
    CHECK(tty_wait_text(t, "finished", 3000));
    CHECK(line_editing(t));
    tty_close(t);
}

/* No shell could wake us up here, so Ctrl-Z must not stop the program. */
static void suspending_without_a_shell(void)
{
    Tty *t = start_child(80, 24);
    tty_send(t, "\x1a");
    CHECK(tty_wait_text(t, "log: resize", 3000));
    CHECK_INT(tty_alt_screen(t), 1);
    tty_send(t, "q");
    CHECK_INT(tty_wait_exit(t, 3000), 7);
    tty_close(t);
}
#endif

int main(int argc, char **argv)
{
    int i;
    self = argv[0];
    setvbuf(stdout, NULL, _IONBF, 0); /* keep the results if we crash */
    if (argc > 1 && strcmp(argv[1], "child") == 0)
        return child_main();
#ifndef _WIN32
    if (argc > 1 && strcmp(argv[1], "shell") == 0)
        return shell_main();
#endif
    if (argc > 1 && strcmp(argv[1], "args") == 0) {
        for (i = 2; i < argc; i++)
            printf("[%s]", argv[i]);
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "modes") == 0)
        return modes_restored() ? 0 : 1;

    RUN(emulator_moves_and_erases);
    RUN(emulator_wraps_and_scrolls);
    RUN(emulator_colours);
    RUN(emulator_ignores_the_unknown);
    RUN(emulator_wide_and_split_characters);
    RUN(emulator_dumps);
    RUN(emulator_survives_noise);
    RUN(pipes_are_refused);
    RUN(screen_is_set_up_and_restored);
    RUN(keys_arrive);
    RUN(mouse_arrives);
    RUN(resizing_is_reported);
    RUN(crashes_restore_the_screen);
    RUN(modes_are_restored);
    RUN(environment_can_be_changed);
    RUN(arguments_arrive_unchanged);
    RUN(two_terminals_at_once);
    RUN(waits_time_out);
    RUN(missing_program_is_reported);
#ifdef _WIN32
    RUN(console_records_are_translated);
#else
    RUN(signals_restore_the_screen);
    RUN(suspending_and_resuming);
    RUN(suspending_without_a_shell);
#endif
    return CHECK_REPORT("tty");
}
