/* term_win.c - terminal access through the Windows console API.
 *
 * Output uses escape sequences, which every Windows 10+ console understands.
 * Input uses ReadConsoleInputW, which reports mouse, resizing and modifiers
 * reliably both in the classic console and inside a pseudo console (Windows
 * Terminal, VS Code). */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include "keys.h"
#include "plat.h"
#include "term.h"
#include "text.h"

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#ifndef DISABLE_NEWLINE_AUTO_RETURN
#define DISABLE_NEWLINE_AUTO_RETURN 0x0008
#endif

/* Alternate screen, hide cursor, no autowrap. The mouse needs no sequences:
 * asking for it here would turn its records into typed characters. */
static const char ENTER[] = "\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[0m\x1b[2J\x1b[H";
static const char LEAVE[] = "\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l";

/* Not every host sends a record when the window size changes, so the size is
 * compared this often while waiting for input. */
#define SLICE_MS 100

static HANDLE con_in, con_out;
static DWORD old_in_mode, old_out_mode;
static UINT old_in_cp, old_out_cp;
static WCHAR old_title[256];
static LPTOP_LEVEL_EXCEPTION_FILTER old_filter;

/* Shared with the thread that Windows starts for Ctrl-Break and closing. */
static volatile LONG active;
static volatile LONG closing;   /* the process is going away: stop drawing */
static volatile LONG interrupted;

static int last_w, last_h;      /* size already known to the caller        */
static DWORD buttons;           /* mouse buttons held at the last record   */
static int wheel;               /* collected fractions of a wheel notch    */
static uint32_t high_surrogate; /* first half of a character beyond U+FFFF */
static Key repeat_key;
static int repeats;             /* copies of repeat_key still to deliver   */
static Key stash;               /* read ahead while merging mouse motion   */

static void write_console(const char *s, size_t len)
{
    WCHAR wide[4096];

    while (len) {
        size_t n = len;
        int wlen, done = 0;
        if (n > sizeof wide / sizeof wide[0]) {
            n = sizeof wide / sizeof wide[0];
            while (n > 1 && ((unsigned char)s[n] & 0xC0) == 0x80)
                n--; /* do not cut a character in half */
        }
        wlen = MultiByteToWideChar(CP_UTF8, 0, s, (int)n, wide,
                                   (int)(sizeof wide / sizeof wide[0]));
        while (done < wlen) {
            DWORD wrote = 0;
            if (!WriteConsoleW(con_out, wide + done, (DWORD)(wlen - done),
                               &wrote, NULL) || !wrote)
                return;
            done += (int)wrote;
        }
        s += n;
        len -= n;
    }
}

void term_restore(void)
{
    if (!InterlockedExchange(&active, 0))
        return;
    write_console(LEAVE, sizeof LEAVE - 1);
    SetConsoleTitleW(old_title);
    /* Leftover mouse and key records are not meant for the shell. */
    FlushConsoleInputBuffer(con_in);
    SetConsoleMode(con_in, old_in_mode | ENABLE_EXTENDED_FLAGS);
    SetConsoleMode(con_out, old_out_mode);
    SetConsoleCP(old_in_cp);
    SetConsoleOutputCP(old_out_cp);
}

static BOOL WINAPI on_ctrl(DWORD event)
{
    if (event == CTRL_C_EVENT) { /* sent by another program, not typed */
        InterlockedExchange(&interrupted, 1);
        return TRUE;
    }
    InterlockedExchange(&closing, 1);
    term_restore();
    return FALSE; /* the default handler ends the process */
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *info)
{
    term_restore();
    return old_filter ? old_filter(info) : EXCEPTION_CONTINUE_SEARCH;
}

static void on_abort(int sig)
{
    term_restore();
    signal(sig, SIG_DFL);
    raise(sig);
}

static int set_modes(void)
{
    DWORD out_mode = ENABLE_PROCESSED_OUTPUT |
                     ENABLE_VIRTUAL_TERMINAL_PROCESSING;

    if (!SetConsoleMode(con_out, out_mode | DISABLE_NEWLINE_AUTO_RETURN) &&
        !SetConsoleMode(con_out, out_mode))
        return -1; /* older than Windows 10 */
    /* EXTENDED_FLAGS without QUICK_EDIT turns off selecting with the mouse,
     * which would freeze the game. Without PROCESSED_INPUT Ctrl-C is a key. */
    if (!SetConsoleMode(con_in, ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT |
                                    ENABLE_WINDOW_INPUT)) {
        SetConsoleMode(con_out, old_out_mode);
        return -1;
    }
    return 0;
}

int term_init(void)
{
    static int registered;

    if (active)
        return 0;
    con_in = GetStdHandle(STD_INPUT_HANDLE);
    con_out = GetStdHandle(STD_OUTPUT_HANDLE);
    /* Fails for files and pipes, which includes mintty without a console. */
    if (!GetConsoleMode(con_in, &old_in_mode) ||
        !GetConsoleMode(con_out, &old_out_mode) || set_modes() != 0)
        return -1;
    old_in_cp = GetConsoleCP();
    old_out_cp = GetConsoleOutputCP();
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
    old_title[0] = L'\0';
    GetConsoleTitleW(old_title, sizeof old_title / sizeof old_title[0]);
    stash.type = KEY_NONE;
    repeats = wheel = 0;
    buttons = 0;
    high_surrogate = 0;
    InterlockedExchange(&active, 1);
    if (!registered) {
        registered = 1;
        atexit(term_restore);
        SetConsoleCtrlHandler(on_ctrl, TRUE);
        old_filter = SetUnhandledExceptionFilter(on_crash);
        signal(SIGABRT, on_abort);
    }
    write_console(ENTER, sizeof ENTER - 1);
    term_size(&last_w, &last_h);
    return 0;
}

void term_size(int *w, int *h)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        *w = info.srWindow.Right - info.srWindow.Left + 1;
        *h = info.srWindow.Bottom - info.srWindow.Top + 1;
    } else {
        *w = 80;
        *h = 24;
    }
}

static int simple_key(Key *k, KeyType type)
{
    memset(k, 0, sizeof *k);
    k->type = type;
    return type != KEY_NONE;
}

/* Keys that mean the same whatever modifiers are held. */
static KeyType cursor_key(WORD vk)
{
    switch (vk) {
    case VK_UP: return KEY_UP;
    case VK_DOWN: return KEY_DOWN;
    case VK_LEFT: return KEY_LEFT;
    case VK_RIGHT: return KEY_RIGHT;
    case VK_HOME: return KEY_HOME;
    case VK_END: return KEY_END;
    case VK_PRIOR: return KEY_PGUP;
    case VK_NEXT: return KEY_PGDN;
    case VK_DELETE: return KEY_DELETE;
    case VK_ESCAPE: return KEY_ESC;
    default: return KEY_NONE;
    }
}

/* Characters beyond U+FFFF arrive as two key events. Returns the complete
 * character, or 0 while the second half is missing. */
static uint32_t join_surrogates(uint32_t ch)
{
    uint32_t high = high_surrogate;
    high_surrogate = 0;
    if (ch >= 0xD800 && ch <= 0xDBFF) {
        high_surrogate = ch;
        return 0;
    }
    if (ch >= 0xDC00 && ch <= 0xDFFF)
        return high ? 0x10000 + ((high - 0xD800) << 10) + (ch - 0xDC00) : 0;
    return ch;
}

static int translate_key(const KEY_EVENT_RECORD *e, Key *k)
{
    DWORD mods = e->dwControlKeyState;
    int alt = (mods & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) != 0;
    int ctrl = (mods & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0;
    WORD vk = e->wVirtualKeyCode;
    uint32_t ch = e->uChar.UnicodeChar;

    if (e->bKeyDown) {
        if (vk == VK_MENU)
            return 0;
        if (cursor_key(vk) != KEY_NONE)
            return simple_key(k, cursor_key(vk));
        /* Alt+key does nothing, as on POSIX, but AltGr (reported as
         * Ctrl+Alt) is how many layouts type '@' or '\'. */
        if (alt && !ctrl)
            return 0;
    } else if (vk != VK_MENU || !ch) {
        return 0; /* only Alt+numpad entry delivers on release */
    }
    if (vk == VK_TAB)
        return simple_key(k, mods & SHIFT_PRESSED ? KEY_BACKTAB : KEY_TAB);
    if (vk == VK_RETURN)
        return simple_key(k, KEY_ENTER);
    if (vk == VK_BACK)
        return simple_key(k, KEY_BACKSPACE);
    if (!ch)
        return 0;
    if (ch < 0x20 || ch == 0x7F)
        return simple_key(k, keys_control(ch));
    ch = join_surrogates(ch);
    if (!keys_printable(ch) || (ctrl && !alt))
        return 0;
    simple_key(k, KEY_CHAR);
    k->ch = ch;
    return 1;
}

static KeyType wheel_key(DWORD state)
{
    wheel += (short)HIWORD(state);
    if (wheel >= WHEEL_DELTA) {
        wheel = 0;
        return KEY_WHEEL_UP;
    }
    if (wheel <= -WHEEL_DELTA) {
        wheel = 0;
        return KEY_WHEEL_DOWN;
    }
    return KEY_NONE;
}

static int translate_mouse(const MOUSE_EVENT_RECORD *e, Key *k)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    KeyType type = KEY_NONE;

    if (e->dwEventFlags & MOUSE_WHEELED) {
        type = wheel_key(e->dwButtonState);
    } else if (e->dwEventFlags & MOUSE_MOVED) {
        type = KEY_HOVER;
        buttons = e->dwButtonState;
    } else if (!(e->dwEventFlags & MOUSE_HWHEELED)) {
        DWORD pressed = e->dwButtonState & ~buttons;
        /* Records tell the buttons held, not which one just changed. */
        if (pressed & FROM_LEFT_1ST_BUTTON_PRESSED)
            type = KEY_CLICK;
        buttons = e->dwButtonState;
    }
    if (!simple_key(k, type))
        return 0;
    /* Positions count from the top of the scrollback, not of the window. */
    k->x = e->dwMousePosition.X;
    k->y = e->dwMousePosition.Y;
    if (GetConsoleScreenBufferInfo(con_out, &info)) {
        k->x -= info.srWindow.Left;
        k->y -= info.srWindow.Top;
    }
    return 1;
}

static int translate(const INPUT_RECORD *rec, Key *k)
{
    if (rec->EventType == MOUSE_EVENT)
        return translate_mouse(&rec->Event.MouseEvent, k);
    if (rec->EventType != KEY_EVENT ||
        !translate_key(&rec->Event.KeyEvent, k))
        return 0; /* window size records only wake us up */
    repeat_key = *k;
    repeats = rec->Event.KeyEvent.wRepeatCount - 1;
    return 1;
}

static int size_changed(void)
{
    int w, h;
    term_size(&w, &h);
    if (w == last_w && h == last_h)
        return 0;
    last_w = w;
    last_h = h;
    return 1;
}

static int next_event(Key *k, int timeout_ms)
{
    uint64_t end = plat_now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);

    for (;;) {
        INPUT_RECORD rec;
        DWORD count = 0;
        uint64_t now;

        if (repeats > 0) {
            repeats--;
            *k = repeat_key;
            return 1;
        }
        if (InterlockedExchange(&interrupted, 0))
            return simple_key(k, KEY_QUIT);
        if (size_changed())
            return simple_key(k, KEY_RESIZE);
        if (!GetNumberOfConsoleInputEvents(con_in, &count))
            return simple_key(k, KEY_QUIT); /* the console is gone */
        if (count) {
            if (!ReadConsoleInputW(con_in, &rec, 1, &count))
                return simple_key(k, KEY_QUIT);
            if (count && translate(&rec, k))
                return 1;
            continue;
        }
        now = plat_now_ms();
        if (now >= end)
            return 0;
        now = end - now;
        WaitForSingleObject(con_in, now < SLICE_MS ? (DWORD)now : SLICE_MS);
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
    /* Moving the mouse sends more records than there are frames. Only the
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
    if (closing)
        return;
    if (active) {
        write_console(s, len);
    } else { /* before term_init, possibly into a file or pipe */
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD wrote = 0;
        while (len && WriteFile(h, s, (DWORD)len, &wrote, NULL) && wrote) {
            s += wrote;
            len -= wrote;
        }
    }
}

ColorDepth term_color_depth(void)
{
    ColorDepth depth;
    if (keys_depth_override(getenv, &depth))
        return depth;
    return DEPTH_TRUE; /* every console that accepts sequences has it */
}

void term_bell(void)
{
    term_write("\a", 1);
}

void term_title(const char *title)
{
    char clean[128];
    text_clean(clean, sizeof clean, title);
    term_write("\x1b]0;", 4);
    term_write(clean, strlen(clean));
    term_write("\a", 1);
}

#else
typedef int term_win_unused; /* ISO C forbids an empty translation unit */
#endif
