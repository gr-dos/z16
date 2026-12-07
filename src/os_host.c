/*
 * os_host.c - the OS layer for the host test build (POSIX)
 *
 * Only for tests: the same interpreter built with the host compiler,
 * with an in-memory 80x25 screen, keys from standard input, and
 * malloc for "far" blocks.  The DOS executable never uses this file.
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "os.h"

/* ---- files ------------------------------------------------------- */

/*
 * Tests inject failures: Z16_HOST_WRITE_FAIL (every write: a full
 * disk), Z16_HOST_FAIL_CLOSE (every close of a file being written),
 * Z16_HOST_FAIL_RENAME=N,M... (the Nth, Mth... rename, from 1).
 */
static int fail_nth(const char *var, unsigned *count)
{
    const char *s = getenv(var);
    char buf[16];
    unsigned n = ++*count;

    if (s == 0)
        return 0;
    snprintf(buf, sizeof buf, "%u", n);
    while (*s) {
        size_t k = strcspn(s, ",");
        if (k == strlen(buf) && strncmp(s, buf, k) == 0)
            return 1;
        s += k;
        if (*s == ',')
            s++;
    }
    return 0;
}

static unsigned rename_count;
static int writing[256];        /* handles opened for writing */

int os_open(const char *path, int mode)
{
    int fd;

    if (mode == OS_CREATE)
        fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    else if (mode == OS_CREATE_NEW)
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    else
        fd = open(path, O_RDONLY);
    if (fd >= 0 && fd < 256)
        writing[fd] = mode != OS_RDONLY;
    return fd;
}

int os_close(int fd)
{
    int w = fd >= 0 && fd < 256 && writing[fd];

    if (close(fd) != 0)
        return -1;
    return w && getenv("Z16_HOST_FAIL_CLOSE") ? -1 : 0;
}

int os_seek(int fd, unsigned long pos)
{
    return lseek(fd, (off_t)pos, SEEK_SET) == (off_t)pos ? 0 : -1;
}

unsigned os_read(int fd, void *buf, unsigned n)
{
    ssize_t got = read(fd, buf, n);

    return got < 0 ? OS_IOERR : (unsigned)got;
}

unsigned os_write(int fd, const void *buf, unsigned n)
{
    ssize_t put;

    if (getenv("Z16_HOST_WRITE_FAIL"))  /* tests: a full disk */
        return OS_IOERR;
    put = write(fd, buf, n);
    return put < 0 ? OS_IOERR : (unsigned)put;
}

long os_filesize(int fd)
{
    off_t end = lseek(fd, 0, SEEK_END);

    if (end < 0 || lseek(fd, 0, SEEK_SET) != 0)
        return -1;
    return (long)end;
}

int os_remove(const char *path)
{
    return unlink(path);
}

int os_rename(const char *from, const char *to)
{
    if (fail_nth("Z16_HOST_FAIL_RENAME", &rename_count))
        return -1;
    /* as DOS: never over an existing file */
    if (link(from, to) != 0)
        return -1;
    return unlink(from) == 0 ? 0 : -1;
}

int os_exists(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0;
}

int os_isdir(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int os_mkdir(const char *path)
{
    return mkdir(path, 0777) == 0 ? 0 : -1;
}

int os_getcwd(int drive, char *buf, unsigned size)
{
    char cwd[4096];

    if (getcwd(cwd, sizeof cwd) == 0 || cwd[0] != '/' ||
        strlen(cwd + 1) >= size)
        return -1;
    strcpy(buf, cwd + 1);
    return 0;
}

/* ---- memory ------------------------------------------------------ */

/* Z16_HOST_FARMAX limits the "conventional memory" (tests). */
static unsigned long far_used;

static unsigned long far_limit(void)
{
    const char *s = getenv("Z16_HOST_FARMAX");

    return s ? strtoul(s, 0, 0) : 600000UL;
}

void *os_faralloc(unsigned long bytes)
{
    unsigned long *p;

    bytes = (bytes + 15) & ~15UL;
    if (bytes == 0 || far_used + bytes > far_limit())
        return 0;
    p = malloc(bytes + 16);
    if (p == 0)
        return 0;
    p[0] = bytes;
    far_used += bytes;
    return (char *)p + 16;
}

void os_farfree(void *p)
{
    if (p) {
        unsigned long *q = (unsigned long *)((char *)p - 16);
        far_used -= q[0];
        free(q);
    }
}

unsigned long os_farmax(void)
{
    return far_limit() - far_used;
}

void *os_farseg(void *p, unsigned paras)
{
    return (char *)p + (unsigned long)paras * 16;
}

void *os_farback(void *p, unsigned n)
{
    return (char *)p - n;
}

void os_farcopy(void *dst, const void *src, unsigned n)
{
    memmove(dst, src, n);
}

void os_farset(void *dst, int c, unsigned n)
{
    memset(dst, c, n);
}

/* ---- time -------------------------------------------------------- */

unsigned long os_ticks(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)ts.tv_sec * 182 / 10 + ts.tv_nsec / 54945055L;
}

/* ---- console ----------------------------------------------------- */

int os_stdin_is_console(void)
{
    return isatty(0);
}

void os_out(const char *s, unsigned n)
{
    fwrite(s, 1, n, stdout);
}

void os_err(const char *s)
{
    fflush(stdout);
    fputs(s, stderr);
}

int os_getline(char *buf, unsigned size)
{
    size_t n;

    fflush(stdout);             /* the prompt, before waiting */
    if (fgets(buf, (int)size, stdin) == 0)
        return -1;
    n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    return (int)n;
}

/* ---- screen: in memory ------------------------------------------- */

#define HROWS 25
#define HCOLS 80
static unsigned short cells[HROWS][HCOLS];

int os_scr_open(struct os_screen *s, int force_mono)
{
    s->rows = HROWS;
    s->cols = HCOLS;
    s->mono = force_mono;
    os_scr_fill(0, 0, HROWS - 1, HCOLS - 1, A_NORMAL);
    return 0;
}

void os_scr_close(void)
{
}

void os_scr_put(int row, int col, int ch, int attr)
{
    cells[row][col] = (unsigned short)(attr << 8 | (ch & 0xFF));
}

int os_scr_get(int row, int col)
{
    return cells[row][col];
}

void os_scr_scroll(int top, int bot, int attr)
{
    if (bot > top)
        memmove(cells[top], cells[top + 1], sizeof cells[0] * (bot - top));
    os_scr_fill(bot, 0, bot, HCOLS - 1, attr);
}

void os_scr_fill(int top, int left, int bot, int right, int attr)
{
    int r, c;

    for (r = top; r <= bot; r++)
        for (c = left; c <= right; c++)
            cells[r][c] = (unsigned short)(attr << 8 | ' ');
}

void os_scr_cursor(int row, int col)
{
}

void os_beep(void)
{
}

/* Keys are bytes of standard input; "\e" followed by a byte is
 * OS_KEY(byte).  At end of input the game is ended (exit status 0). */
int os_key(unsigned long timeout)
{
    int c = getchar();

    if (c == EOF)
        return -2;
    if (c == '\n')
        return '\r';
    if (c == 0x1B) {
        c = getchar();
        return c == EOF ? -2 : OS_KEY(c);
    }
    return c;
}
