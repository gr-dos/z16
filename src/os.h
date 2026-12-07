/*
 * os.h - the operating-system layer under the interpreter
 *
 * Two implementations: os_dos.c (real-mode DOS through libc16, DOS
 * memory blocks, direct video memory and the BIOS keyboard) and
 * os_host.c (a POSIX host build used only for tests, with an in-memory
 * screen).  Everything else is shared.
 */

#ifndef Z16_OS_H
#define Z16_OS_H

#ifdef Z16_HOST
#define FAR
#define OS_SEP "/"
#else
#define FAR __far
#define OS_SEP "\\"            /* joins the parts of a path */
#endif

typedef unsigned char  zbyte;
typedef unsigned short zword;
typedef unsigned long  zaddr;

/* ---- files ------------------------------------------------------- */

#define OS_RDONLY     0
#define OS_CREATE     1         /* create or truncate, write only */
#define OS_CREATE_NEW 2         /* create, write only; -1 if it exists */

#define OS_IOERR  ((unsigned)-1)

int      os_open(const char *path, int mode);   /* handle, or -1 */
int      os_close(int fd);                      /* 0, or -1 */
int      os_seek(int fd, unsigned long pos);    /* 0, or -1 */
unsigned os_read(int fd, void FAR *buf, unsigned n);        /* or OS_IOERR */
unsigned os_write(int fd, const void FAR *buf, unsigned n); /* or OS_IOERR */
long     os_filesize(int fd);                   /* or -1 */
int      os_remove(const char *path);
/* 0, or -1; fails if TO exists (as DOS does, on every system). */
int      os_rename(const char *from, const char *to);
int      os_exists(const char *path);
int      os_isdir(const char *path);         /* 1 if a directory */
int      os_mkdir(const char *path);         /* 0, or -1 */
/*
 * The current directory of DRIVE (1 for A:, 0 for the current drive;
 * the host build has one), without the drive or the leading separator:
 * "" at the root.  0, or -1 if it cannot be found or does not fit.
 */
int      os_getcwd(int drive, char *buf, unsigned size);

/* ---- memory ------------------------------------------------------ */

/*
 * A block outside the near heap, at offset 0 of its own paragraph on
 * DOS.  At most 65536 bytes are addressed through one pointer; larger
 * blocks are divided by os_farseg.  NULL if there is not enough memory.
 */
void FAR *os_faralloc(unsigned long bytes);
void      os_farfree(void FAR *p);
unsigned long os_farmax(void);          /* largest block available */
/* The pointer N paragraphs (16-byte units) past P, offset kept. */
void FAR *os_farseg(void FAR *p, unsigned paras);
/* The pointer N bytes before P (N at most 4096), for indexing from N
 * on: P must not be at the very start of memory. */
void FAR *os_farback(void FAR *p, unsigned n);
void      os_farcopy(void FAR *dst, const void FAR *src, unsigned n);
void      os_farset(void FAR *dst, int c, unsigned n);

/* ---- time -------------------------------------------------------- */

unsigned long os_ticks(void);   /* about 18.2 per second */
#define OS_TICKS_PER_10S 182

/* ---- console ----------------------------------------------------- */

int  os_stdin_is_console(void);
void os_out(const char *s, unsigned n);         /* standard output */
void os_err(const char *s);                     /* standard error */
int  os_getline(char *buf, unsigned size);      /* standard input; -1 at EOF */

/* ---- screen (screen mode only) ----------------------------------- */

struct os_screen {
    int rows, cols;
    int mono;           /* monochrome adapter, or forced */
};

/* Text attributes, PC style: background << 4 | foreground. */
#define A_NORMAL   0x07
#define A_BOLD     0x0F
#define A_REVERSE  0x70
#define A_ULINE    0x01         /* MDA only */

int  os_scr_open(struct os_screen *s, int force_mono);
void os_scr_close(void);
void os_scr_put(int row, int col, int ch, int attr);
int  os_scr_get(int row, int col);              /* attr << 8 | ch */
/* Scroll rows top..bot (inclusive) up one line, blank the last. */
void os_scr_scroll(int top, int bot, int attr);
void os_scr_fill(int top, int left, int bot, int right, int attr);
void os_scr_cursor(int row, int col);
void os_beep(void);

/*
 * The next key: a character 1..255, or OS_KEY(scan) for an extended
 * key, or -1 if TIMEOUT ticks pass first (timeout 0: wait for ever).
 */
#define OS_KEY(scan)  (0x100 | (scan))
#define OS_KEY_EOF    (-2)      /* host build: input exhausted */
int  os_key(unsigned long timeout);

#endif
