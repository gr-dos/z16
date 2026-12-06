/*
 * z16 - a text-only Z-machine interpreter for 16-bit DOS
 *
 * Command line handling.  Plays Version 3 and Version 5 story files
 * (Z-machine Standard 1.0); the version is read from the story header.
 */

#include <string.h>

#include "os.h"

#ifndef VERSION
#define VERSION   "unknown"
#endif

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
        "  -h, -?, --help  display this help and exit\n"
        "      --version   output version information and exit\n");
}

int main(int argc, char **argv)
{
    const char *story = 0;
    int i;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0 ||
            strcmp(a, "-?") == 0) {
            usage();
            return 0;
        } else if (strcmp(a, "--version") == 0) {
            say("z16 (dos-z16) " VERSION "\n");
            return 0;
        } else if (a[0] == '-' && a[1] != '\0') {
            bad_arg("unrecognized option", a);
            return 1;
        } else if (story != 0) {
            bad_arg("extra operand", a);
            return 1;
        } else {
            story = a;
        }
    }
    if (story == 0) {
        os_err("z16: no story file given\n"
               "Try 'z16 --help' for more information.\n");
        return 1;
    }
    os_err("z16: not yet implemented\n");
    return 3;
}
