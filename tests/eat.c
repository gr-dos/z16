/*
 * eat - run a program with only KB KiB of conventional memory free
 *
 * Test helper for tests/run.sh: allocates every free paragraph but
 * KB KiB (INT 21h function 48h), runs PROG with P_WAIT, and exits with
 * its exit status, so z16's low-memory handling is tested on DOS.
 *
 * usage: eat KB PROG [ARG]...
 */

#include <dos.h>
#include <process.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    union REGS r;
    unsigned keep, largest;

    if (argc < 3)
        return 255;
    keep = (unsigned)atoi(argv[1]) * 64;    /* KiB to paragraphs */
    r.h.ah = 0x48;
    r.x.bx = 0xFFFF;
    intdos(&r, &r);
    largest = r.x.bx;
    if (largest > keep) {
        r.h.ah = 0x48;
        r.x.bx = largest - keep;
        intdos(&r, &r);
        if (r.x.cflag)
            return 254;
    }
    return spawnv(P_WAIT, argv[2], argv + 2);
}
