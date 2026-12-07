/*
 * os_dos.c - the OS layer for real-mode DOS (libc16, small model)
 *
 * Files are DOS handles through INT 21h, so reads go straight into far
 * buffers.  Story memory is DOS memory blocks (INT 21h function 48h),
 * outside DGROUP; the program never calls malloc, whose small-model
 * heap grows the program's own block and could not once a block is
 * allocated above it.  The screen is written directly to video memory
 * and the keyboard read through the BIOS, so neither needs ANSI.SYS.
 */

#include <direct.h>
#include <dos.h>
#include <io.h>
#include <stdio.h>
#include <string.h>

#include "os.h"

/* ---- files ------------------------------------------------------- */

/* INT 21h 5Bh, create a new file: fails if it exists.  DOS 2 lacks
 * it (error 1), so there the name is checked first. */
static int create_new(const char *path)
{
    union REGS r;
    struct SREGS sr;
    int h;

    segread(&sr);
    r.h.ah = 0x5B;
    r.x.cx = 0;
    r.x.dx = (unsigned)path;
    intdosx(&r, &r, &sr);
    if (!r.x.cflag)
        return r.x.ax;
    if (r.x.ax != 1 || os_exists(path) || _dos_creat(path, 0, &h) != 0)
        return -1;
    return h;
}

int os_open(const char *path, int mode)
{
    int h;

    if (mode == OS_CREATE_NEW)
        return create_new(path);
    if (mode == OS_CREATE) {
        if (_dos_creat(path, 0, &h) != 0)
            return -1;
    } else if (_dos_open(path, 0, &h) != 0) {
        return -1;
    }
    return h;
}

int os_close(int fd)
{
    return _dos_close(fd) == 0 ? 0 : -1;
}

int os_seek(int fd, unsigned long pos)
{
    union REGS r;

    r.x.ax = 0x4200;
    r.x.bx = fd;
    r.x.cx = (unsigned)(pos >> 16);
    r.x.dx = (unsigned)pos;
    intdos(&r, &r);
    return r.x.cflag ? -1 : 0;
}

unsigned os_read(int fd, void FAR *buf, unsigned n)
{
    unsigned got;

    if (_dos_read(fd, buf, n, &got) != 0)
        return OS_IOERR;
    return got;
}

unsigned os_write(int fd, const void FAR *buf, unsigned n)
{
    unsigned put;

    if (n == 0)
        return 0;               /* a zero count would truncate */
    if (_dos_write(fd, buf, n, &put) != 0)
        return OS_IOERR;
    return put;
}

long os_filesize(int fd)
{
    union REGS r;
    long size;

    r.x.ax = 0x4202;
    r.x.bx = fd;
    r.x.cx = 0;
    r.x.dx = 0;
    intdos(&r, &r);
    if (r.x.cflag)
        return -1;
    size = (long)r.x.dx << 16 | r.x.ax;
    if (os_seek(fd, 0) != 0)
        return -1;
    return size;
}

int os_remove(const char *path)
{
    return remove(path);
}

int os_rename(const char *from, const char *to)
{
    return rename(from, to);
}

int os_exists(const char *path)
{
    unsigned attr;

    return _dos_getfileattr(path, &attr) == 0;
}

int os_isdir(const char *path)
{
    unsigned attr;

    return _dos_getfileattr(path, &attr) == 0 && (attr & _A_SUBDIR);
}

int os_mkdir(const char *path)
{
    return mkdir(path) == 0 ? 0 : -1;
}

/* INT 21h 47h, which any DOS has (DOS 2 and later), into a buffer of
 * at least 64 bytes (the small model: the stack is in DGROUP too). */
int os_getcwd(int drive, char *buf, unsigned size)
{
    union REGS r;
    struct SREGS sr;

    if (size < 64)
        return -1;
    segread(&sr);
    r.h.ah = 0x47;
    r.h.dl = (unsigned char)drive;
    r.x.si = (unsigned)buf;
    intdosx(&r, &r, &sr);
    return r.x.cflag ? -1 : 0;
}

/* ---- memory ------------------------------------------------------ */

void FAR *os_faralloc(unsigned long bytes)
{
    union REGS r;
    unsigned long paras = (bytes + 15) >> 4;

    if (paras == 0 || paras > 0xFFFFUL)
        return 0;
    r.h.ah = 0x48;
    r.x.bx = (unsigned)paras;
    intdos(&r, &r);
    if (r.x.cflag)
        return 0;
    return MK_FP(r.x.ax, 0);
}

void os_farfree(void FAR *p)
{
    union REGS r;
    struct SREGS s;

    if (p == 0)
        return;
    segread(&s);
    s.es = FP_SEG(p);
    r.h.ah = 0x49;
    intdosx(&r, &r, &s);
}

unsigned long os_farmax(void)
{
    union REGS r;

    r.h.ah = 0x48;
    r.x.bx = 0xFFFF;
    intdos(&r, &r);
    return (unsigned long)r.x.bx << 4;
}

void FAR *os_farseg(void FAR *p, unsigned paras)
{
    return MK_FP(FP_SEG(p) + paras, FP_OFF(p));
}

void FAR *os_farback(void FAR *p, unsigned n)
{
    unsigned paras = (n + 15) >> 4;

    return MK_FP(FP_SEG(p) - paras, FP_OFF(p) + (paras << 4) - n);
}

void os_farcopy(void FAR *dst, const void FAR *src, unsigned n)
{
    _fmemcpy(dst, src, n);
}

void os_farset(void FAR *dst, int c, unsigned n)
{
    unsigned char FAR *d = dst;

    while (n--)
        *d++ = (unsigned char)c;
}

/* ---- time -------------------------------------------------------- */

unsigned long os_ticks(void)
{
    volatile unsigned long FAR *t = MK_FP(0x0040, 0x006C);
    unsigned long a, b;

    do {                        /* the timer interrupt may update it */
        a = *t;
        b = *t;
    } while (a != b);
    return a;
}

/* ---- console ----------------------------------------------------- */

int os_stdin_is_console(void)
{
    return isatty(0);
}

void os_out(const char *s, unsigned n)
{
    write(1, s, n);
}

void os_err(const char *s)
{
    write(2, s, strlen(s));
}

int os_getline(char *buf, unsigned size)
{
    unsigned n;

    if (fgets(buf, size, stdin) == 0)
        return -1;
    n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    return (int)n;
}

/* ---- screen ------------------------------------------------------ */

static unsigned FAR *video;
static int scr_rows, scr_cols;

int os_scr_open(struct os_screen *s, int force_mono)
{
    union REGS r;
    unsigned char rows;

    /* Equipment word bits 4-5 = 11: monochrome adapter (MDA, Hercules) */
    unsigned equip = *(unsigned FAR *)MK_FP(0x0040, 0x0010);

    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    if ((equip & 0x30) == 0x30 && r.h.al != 7) {
        r.x.ax = 0x0007;
        int86(0x10, &r, &r);
        r.h.ah = 0x0F;
        int86(0x10, &r, &r);
    }
    if (r.h.al == 7 || (equip & 0x30) == 0x30) {
        video = MK_FP(0xB000, 0);
        s->mono = 1;
    } else {
        if (r.h.al != 2 && r.h.al != 3) {
            r.x.ax = 0x0003;    /* 80x25 colour text */
            int86(0x10, &r, &r);
            r.h.ah = 0x0F;
            int86(0x10, &r, &r);
        }
        video = MK_FP(0xB800, 0);
        s->mono = force_mono || r.h.al == 2;
    }
    scr_cols = r.h.ah;
    if (scr_cols < 40)
        return -1;
    /* EGA and later keep rows - 1 here; older BIOSes leave it 0. */
    rows = *(unsigned char FAR *)MK_FP(0x0040, 0x0084);
    scr_rows = (rows >= 24 && rows < 60) ? rows + 1 : 25;
    if (!s->mono) {
        r.x.ax = 0x1003;        /* EGA+: intensity, not blink */
        r.x.bx = 0;
        int86(0x10, &r, &r);
    }
    s->rows = scr_rows;
    s->cols = scr_cols;
    return 0;
}

void os_scr_close(void)
{
    os_scr_cursor(scr_rows - 1, 0);
}

void os_scr_put(int row, int col, int ch, int attr)
{
    video[row * scr_cols + col] = (unsigned)(attr << 8) | (unsigned char)ch;
}

int os_scr_get(int row, int col)
{
    return (int)video[row * scr_cols + col];
}

void os_scr_scroll(int top, int bot, int attr)
{
    union REGS r;

    r.x.ax = 0x0601;
    r.h.bh = (unsigned char)attr;
    r.h.ch = (unsigned char)top;
    r.h.cl = 0;
    r.h.dh = (unsigned char)bot;
    r.h.dl = (unsigned char)(scr_cols - 1);
    int86(0x10, &r, &r);
}

void os_scr_fill(int top, int left, int bot, int right, int attr)
{
    unsigned cell = (unsigned)(attr << 8) | ' ';
    int row, col;

    for (row = top; row <= bot; row++) {
        unsigned FAR *p = video + row * scr_cols + left;
        for (col = left; col <= right; col++)
            *p++ = cell;
    }
}

void os_scr_cursor(int row, int col)
{
    union REGS r;

    r.h.ah = 0x02;
    r.h.bh = 0;
    r.h.dh = (unsigned char)row;
    r.h.dl = (unsigned char)col;
    int86(0x10, &r, &r);
}

void os_beep(void)
{
    union REGS r;

    r.x.ax = 0x0E07;            /* teletype BEL: the PC speaker */
    r.x.bx = 0;
    int86(0x10, &r, &r);
}

int os_key(unsigned long timeout)
{
    union REGS r;
    unsigned long start = os_ticks();

    /*
     * A key is waiting when the BIOS buffer's head and tail differ
     * (0040:001A, 0040:001C); union REGS has no flags for INT 16h
     * function 01h's ZF.
     */
    volatile unsigned FAR *head = MK_FP(0x0040, 0x001A);

    while (timeout != 0 && head[0] == head[1]) {
        if (os_ticks() - start >= timeout)
            return -1;
    }
    r.h.ah = 0x00;
    int86(0x16, &r, &r);
    if (r.h.al != 0 && r.h.al != 0xE0)
        return r.h.al;
    return OS_KEY(r.h.ah);
}
