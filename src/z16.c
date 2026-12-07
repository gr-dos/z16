/*
 * z16 - a text-only Z-machine interpreter for 16-bit DOS
 *
 * Command line handling, startup and shutdown.  Plays Version 3 and
 * Version 5 story files (Z-machine Standard 1.0); the version is read
 * from the story header, not the file name.
 */

#include <stdlib.h>
#include <string.h>

#include "zm.h"

#ifndef VERSION
#define VERSION   "unknown"
#endif

#define DEFAULT_CACHE_KB 64

char story_base[9] = "STORY";

static int screen_up;
static int stats;
static unsigned long start_ticks;

static void say(const char *s)
{
    os_out(s, strlen(s));
}

/* "z16: WHAT 'ARG'" and the --help hint, to standard error. */
static void bad_arg(const char *what, const char *arg)
{
    os_err("z16: ");
    os_err(what);
    os_err(" '");
    os_err(arg);
    os_err("'\nTry 'z16 --help' for more information.\n");
}

static void usage(void)
{
    say("Usage: z16 [OPTION]... STORY\n"
        "Play a Version 3 or Version 5 Z-machine story file.\n"
        "\n"
        "  -c KB       story cache size in KiB (default 64; 0 for the least)\n"
        "  -m          monochrome: no colours, MDA-style attributes\n"
        "  -d          stream mode: text on standard output, commands from\n"
        "              standard input (the default when input is redirected)\n"
        "  -w COLS     stream mode line width (default 80, 0 for no wrapping)\n"
        "  -s SEED     fixed random number seed (repeatable games)\n"
        "  -u LEVELS   levels of undo, 0 to 8 (default 1; 0 saves memory)\n"
        "  -k FILE     keystrokes from FILE first; the game ends after them\n"
        "  -S FILE     write the screen (character, attribute) to FILE at exit\n"
        "  -v          report cache statistics at exit\n"
        "  -h, -?, --help  display this help and exit\n"
        "      --version   output version information and exit\n"
        "\n"
        "Exit status: 0 the game ended, 1 bad usage, 2 the story could not\n"
        "be loaded, 3 fatal error during play.\n");
}

static void hex(char *buf, unsigned long v)
{
    static const char digits[] = "0123456789ABCDEF";
    int i;

    buf[0] = '$';
    for (i = 0; i < 5; i++)
        buf[1 + i] = digits[(v >> (4 * (4 - i))) & 15];
    buf[6] = '\0';
}

static void shutdown(void)
{
    io_close();
    if (screen_up) {
        scr_close();
        screen_up = 0;
    }
}

void fatal_addr(const char *msg, zaddr a)
{
    char h[8];

    shutdown();
    os_err("z16: fatal error: ");
    os_err(msg);
    if (a != (zaddr)-1) {
        hex(h, a);
        os_err(" (");
        os_err(h);
        os_err(")");
    }
    hex(h, vm_op_pc());
    os_err(" at PC ");
    os_err(h);
    os_err("\n");
    mem_close();
    exit(EXIT_FATAL);
}

void fatal(const char *msg)
{
    fatal_addr(msg, (zaddr)-1);
}

static void set_base(const char *path)
{
    const char *p = path, *s;
    int n = 0;

    for (s = path; *s; s++)
        if (*s == '\\' || *s == '/' || *s == ':')
            p = s + 1;
    while (p[n] && p[n] != '.' && n < 8) {
        char c = p[n];
        story_base[n] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
        n++;
    }
    if (n > 0)
        story_base[n] = '\0';
}

static int number(const char *s, unsigned long *v)
{
    char *end;

    if (*s < '0' || *s > '9')
        return 0;
    *v = strtoul(s, &end, 10);
    return *end == '\0';
}

static char *ultoa10(unsigned long v, char *buf)
{
    char *p = buf + 11;

    *p = '\0';
    do {
        *--p = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    return p;
}

static void report_stats(void)
{
    char buf[12];

    say("z16: cache ");
    say(ultoa10((unsigned long)mem_stats.slots * PAGE_SIZE / 1024, buf));
    say(" KiB, dynamic ");
    say(ultoa10(res_size / 1024, buf));
    say(" KiB, hits ");
    say(ultoa10(mem_stats.hits, buf));
    say(", misses ");
    say(ultoa10(mem_stats.misses, buf));
    say(", ticks ");
    say(ultoa10(os_ticks() - start_ticks, buf));
    say("\n");
}

int main(int argc, char **argv)
{
    struct scr_opts so;
    const char *story = 0;
    unsigned long cache_kb = DEFAULT_CACHE_KB, v;
    unsigned long undo = 1;
    int i, r;
    char err[100];

    memset(&so, 0, sizeof so);
    so.width = 80;
    so.stream = !os_stdin_is_console();

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *arg = i + 1 < argc ? argv[i + 1] : 0;

        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0 ||
            strcmp(a, "-?") == 0) {
            usage();
            return EXIT_OK;
        } else if (strcmp(a, "--version") == 0) {
            say("z16 (dos-z16) " VERSION "\n");
            return EXIT_OK;
        } else if (strcmp(a, "-m") == 0) {
            so.force_mono = 1;
        } else if (strcmp(a, "-d") == 0) {
            so.stream = 1;
        } else if (strcmp(a, "-v") == 0) {
            stats = 1;
        } else if (strcmp(a, "-c") == 0 || strcmp(a, "-w") == 0 ||
                   strcmp(a, "-s") == 0 || strcmp(a, "-u") == 0) {
            if (!arg || !number(arg, &v) || v > 65535UL ||
                (a[1] == 'u' && v > 8) || (a[1] == 'w' && v > 132)) {
                bad_arg("invalid number for option", a);
                return EXIT_USAGE;
            }
            if (a[1] == 'c')
                cache_kb = v;
            else if (a[1] == 'u')
                undo = v;
            else if (a[1] == 'w')
                so.width = (int)v;
            else {
                rnd_seed_option = (zword)v;
                rnd_fixed = 1;
            }
            i++;
        } else if (strcmp(a, "-k") == 0 || strcmp(a, "-S") == 0) {
            if (!arg) {
                bad_arg("missing file name for option", a);
                return EXIT_USAGE;
            }
            if (a[1] == 'k')
                so.keys = arg;
            else
                so.dump = arg;
            i++;
        } else if (a[0] == '-' && a[1] != '\0') {
            bad_arg("unrecognized option", a);
            return EXIT_USAGE;
        } else if (story != 0) {
            bad_arg("extra operand", a);
            return EXIT_USAGE;
        } else {
            story = a;
        }
    }
    if (story == 0) {
        os_err("z16: no story file given\n"
               "Try 'z16 --help' for more information.\n");
        return EXIT_USAGE;
    }
    if (so.keys)
        so.stream = 0;
    set_base(story);
    save_init(story);

    if (mem_open(story, (unsigned)cache_kb, (unsigned)undo, err) != 0) {
        os_err("z16: ");
        os_err(err);
        os_err("\n");
        mem_close();
        return EXIT_STORY;
    }
    r = scr_open(&so);
    if (r != 0) {
        os_err(r == -2 ? "z16: cannot open the keystroke file\n"
                       : "z16: unsupported video mode\n");
        mem_close();
        return EXIT_USAGE;
    }
    screen_up = 1;
    start_ticks = os_ticks();
    scr_start();
    vm_init();
    vm_run();
    shutdown();
    mem_close();
    if (stats)
        report_stats();
    return EXIT_OK;
}
