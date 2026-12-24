/* Plays the finished program in a pseudo terminal, as a person would. */
#include "tty.c"

#include "check.h"

#ifdef _WIN32
#define GAME ".\\cludo.exe"
#else
#define GAME "./cludo"
#endif

#define WAIT 8000

/* Forget settings and saves from an earlier run of these tests. */
static void clear_home(const char *home)
{
    static const char *const files[] = {"config.ini", "stats.ini", "save0.sav",
                                        "save1.sav", "save2.sav"};
    char path[80];
    size_t i;
    for (i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(path, sizeof path, "build/e2e/%s/%s", home, files[i]);
        remove(path);
    }
}

/* Every program gets its own data folder below build/, never the real one. */
static Tty *start(const char *home, const char *const extra[], int w, int h)
{
    const char *argv[12] = {GAME, "--name", home};
    char dir[64];
    const char *env[2] = {dir, NULL};
    int i;
    clear_home(home);
    snprintf(dir, sizeof dir, "CLUDO_HOME=build/e2e/%s", home);
    for (i = 0; extra && extra[i] && i < 8; i++)
        argv[3 + i] = extra[i];
    return tty_start(argv, env, w, h);
}

static void quit(Tty *t)
{
    tty_send(t, TTY_CTRL_C);
    CHECK_INT(tty_wait_exit(t, WAIT), 0);
    CHECK_INT(tty_alt_screen(t), 0);
    tty_close(t);
}

/* Click a text as soon as it is on the screen. */
static int click(Tty *t, const char *text)
{
    return tty_wait_text(t, text, WAIT) && tty_click_text(t, text);
}

static void esc(Tty *t)
{
    tty_send(t, TTY_ESC);
    tty_pump(t, 100); /* so that the next key does not read as Alt+key */
}

static void pages_open_and_close(void)
{
    Tty *t = start("Pages", NULL, 80, 24);
    CHECK(tty_wait_text(t, "Quick game", WAIT));
    CHECK(click(t, "How to play"));
    CHECK(tty_wait_text(t, "The goal", WAIT));
    tty_send(t, TTY_RIGHT);
    CHECK(tty_wait_text(t, "Capturing and safety", WAIT));
    esc(t);
    CHECK(tty_wait_gone(t, "Capturing and safety", WAIT));
    CHECK(click(t, "Statistics"));
    CHECK(tty_wait_text(t, "Against bots", WAIT));
    esc(t);
    CHECK(tty_wait_gone(t, "Against bots", WAIT));
    CHECK(click(t, "Settings"));
    CHECK(tty_wait_text(t, "Midnight", WAIT));
    CHECK(click(t, "Theme"));
    CHECK(tty_wait_gone(t, "Midnight", WAIT));
    esc(t);
    CHECK(tty_wait_gone(t, "Animation speed", WAIT));
    quit(t);
}

static void small_window_asks_for_space(void)
{
    Tty *t = start("Small", NULL, 100, 30);
    CHECK(tty_wait_text(t, "Quick game", WAIT));
    tty_resize(t, 60, 20);
    CHECK(tty_wait_text(t, "Please enlarge the window", WAIT));
    tty_resize(t, 100, 32);
    CHECK(tty_wait_text(t, "Quick game", WAIT));
    quit(t);
}

/* Roll, save, leave, load. */
static void a_game_can_be_saved_and_loaded(void)
{
    static const char *const seed[] = {"--seed", "3", NULL};
    Tty *t = start("Saver", seed, 100, 30);
    CHECK(tty_wait_text(t, "Quick game", WAIT));
    CHECK(click(t, "Play on this device"));
    CHECK(tty_wait_text(t, "House rules", WAIT));
    CHECK(click(t, "Start the game"));
    CHECK(tty_wait_text(t, "Press SPACE to roll", WAIT));
    tty_send(t, " ");
    CHECK(tty_wait_text(t, "rolled", WAIT));
    CHECK(tty_wait_text(t, "SPACE", WAIT));
    esc(t);
    CHECK(tty_wait_text(t, "Paused", WAIT));
    CHECK(click(t, "Save game"));
    CHECK(tty_wait_text(t, "2: ", WAIT));
    CHECK(click(t, "2: "));
    CHECK(tty_wait_text(t, "Game saved", WAIT));
    CHECK(click(t, "Main menu"));
    CHECK(tty_wait_text(t, "Continue", WAIT));
    CHECK(click(t, "Load game"));
    CHECK(tty_wait_text(t, "Slot 2", WAIT));
    CHECK(click(t, "Slot 2"));
    CHECK(tty_wait_text(t, "The game goes on", WAIT));
    quit(t);
}

/* Bots at instant speed play a whole game on screen. */
static void a_whole_game_reaches_the_results(void)
{
    static const char *const seed[] = {"--seed", "11", NULL};
    Tty *t = start("Winner", seed, 120, 30);
    int i, done = 0;
    CHECK(tty_wait_text(t, "Quick game", WAIT));
    CHECK(click(t, "Play on this device"));
    CHECK(tty_wait_text(t, "House rules", WAIT));
    tty_send(t, TTY_TAB TTY_RIGHT); /* the Quick rule set */
    CHECK(tty_wait_text(t, "Quick", WAIT));
    tty_send(t, "s");
    CHECK(tty_wait_text(t, "Press SPACE to roll", WAIT));
    tty_send(t, "ff"); /* normal -> fast -> instant */
    CHECK(tty_wait_text(t, "Speed: instant", WAIT));
    for (i = 0; i < 4000 && !done; i++) {
        tty_send(t, " ");
        tty_pump(t, 5);
        done = tty_find(t, "play again", NULL, NULL);
    }
    CHECK(done);
    CHECK(tty_find(t, "wins!", NULL, NULL));
    quit(t);
}

/* Two programs on this machine: one hosts, the other joins and chats. */
/* A host and a guest who is ready, both in the host's room. */
static void open_room(Tty **host, const char *host_name,
                      Tty **guest, const char *guest_name)
{
    static const char *const host_args[] = {"--host", NULL};
    char address[40] = "127.0.0.1:", text[64];
    const char *join_args[] = {"--join", address, NULL};
    Tty *h = start(host_name, host_args, 120, 30), *g;
    int x = 0, y = 0;
    const char *line;

    CHECK(tty_wait_text(h, "Open the room", WAIT));
    tty_send(h, "s");
    CHECK(tty_wait_text(h, "How to join", WAIT));
    /* The port depends on what is free; the address box shows it. */
    CHECK(tty_find(h, ":476", &x, &y));
    line = tty_line(h, y);
    line = strstr(line, ":476");
    snprintf(address, sizeof address, "127.0.0.1%.6s", line ? line : ":47650");

    g = start(guest_name, join_args, 100, 30);
    snprintf(text, sizeof text, "Room: %s's room", host_name);
    CHECK(tty_wait_text(g, text, WAIT));
    snprintf(text, sizeof text, "%s joined", guest_name);
    CHECK(tty_wait_text(h, text, WAIT));
    CHECK(tty_wait_text(h, "not ready", WAIT));
    tty_send(g, "r");
    CHECK(tty_wait_gone(h, "not ready", WAIT));
    *host = h;
    *guest = g;
}

static void two_devices_play_over_the_network(void)
{
    Tty *h, *g;
    int i;
    open_room(&h, "Hannah", &g, "Gustav");
    tty_send(g, "thello there" TTY_ENTER);
    CHECK(tty_wait_text(h, "Gustav: hello there", WAIT));
    CHECK(tty_wait_text(g, "Gustav: hello there", WAIT));
    tty_send(h, "s");
    CHECK(tty_wait_text(g, "Log and chat", WAIT));
    CHECK(tty_wait_text(h, "Log and chat", WAIT));

    /* Both press keys; each may only act on its own turn. */
    for (i = 0; i < 60; i++) {
        tty_send(h, " ");
        tty_send(g, " ");
        tty_pump(h, 60);
        tty_pump(g, 60);
    }
    CHECK(tty_wait_text(g, "Hannah rolled", WAIT));
    CHECK(tty_wait_text(g, "Gustav rolled", WAIT));
    CHECK(tty_wait_text(h, "Gustav rolled", WAIT));

    quit(g); /* a bot takes over */
    CHECK(tty_wait_text(h, "a bot fills in", WAIT));
    quit(h);
}

/* The host leaves on purpose: nothing to reconnect to, so say so at once. */
static void guests_learn_that_the_host_left(void)
{
    Tty *h, *g;
    open_room(&h, "Harald", &g, "Greta");
    tty_send(h, "s");
    CHECK(tty_wait_text(g, "Log and chat", WAIT));
    CHECK(tty_wait_text(h, "Log and chat", WAIT));
    esc(h);
    CHECK(click(h, "Leave the game"));
    CHECK(tty_wait_text(h, "Stay", WAIT));
    tty_send(h, TTY_LEFT TTY_ENTER); /* "Stay" is preselected */
    CHECK(tty_wait_text(g, "The host closed the game", 5000));
    quit(g);
    quit(h);
}

/* The dots of the die on display. */
static int die_dots(Tty *t)
{
    char *screen = tty_dump(t, 0), *from, *to;
    int dots = 0;
    from = screen ? strstr(screen, " Dice ") : NULL;
    to = from ? strstr(from, " Log ") : NULL;
    if (to) {
        *to = '\0';
        while ((from = strstr(from, "\xE2\x97\x8F")) != NULL) {
            dots++;
            from += 3;
        }
    }
    free(screen);
    return dots;
}

/* Roll, leave before moving, continue: the die must still show the roll. */
static void a_rolled_die_survives_leaving(void)
{
    static const char *const seed[] = {"--seed", "4", NULL};
    Tty *t = start("Dora", seed, 100, 30);
    int i, dots;
    CHECK(click(t, "Play on this device"));
    CHECK(click(t, "Start the game"));
    CHECK(tty_wait_text(t, "SPACE to roll", WAIT));
    for (i = 0; i < 400 && !tty_find(t, "Choose a token", NULL, NULL); i++) {
        if (tty_find(t, "SPACE to roll", NULL, NULL) ||
            tty_find(t, "again: SPACE", NULL, NULL))
            tty_send(t, " ");
        tty_pump(t, 40);
    }
    CHECK(tty_find(t, "Choose a token", NULL, NULL));
    dots = die_dots(t);
    CHECK(dots >= 1 && dots <= 6);
    esc(t);
    CHECK(click(t, "Main menu"));
    CHECK(click(t, "Continue"));
    CHECK(tty_wait_text(t, "Choose a token", WAIT));
    CHECK_INT(die_dots(t), dots);
    quit(t);
}

int main(int argc, char **argv)
{
    static void (*const tests[])(void) = {
        pages_open_and_close, small_window_asks_for_space,
        a_game_can_be_saved_and_loaded, a_whole_game_reaches_the_results,
        two_devices_play_over_the_network, guests_learn_that_the_host_left,
        a_rolled_die_survives_leaving
    };
    /* A number runs one test alone, so they can run side by side. */
    if (argc > 1) {
        tests[(unsigned)(argv[1][0] - '0') % (sizeof tests / sizeof *tests)]();
        return CHECK_REPORT(argv[1]);
    }
    RUN(pages_open_and_close);
    RUN(small_window_asks_for_space);
    RUN(a_game_can_be_saved_and_loaded);
    RUN(a_whole_game_reaches_the_results);
    RUN(two_devices_play_over_the_network);
    RUN(guests_learn_that_the_host_left);
    RUN(a_rolled_die_survives_leaving);
    return CHECK_REPORT("e2e");
}
