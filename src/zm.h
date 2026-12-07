/*
 * zm.h - Z-machine state shared by the interpreter's modules
 *
 * Memory (mem.c): the story's dynamic memory, rounded up to whole
 * cache pages, is resident in one far block; every other byte is read
 * through a disk-backed cache of PAGE_SIZE-byte pages.  Byte addresses
 * are 32 bits (zaddr) because V5 stories reach 256 KiB.
 */

#ifndef Z16_ZM_H
#define Z16_ZM_H

#include "os.h"

/* ---- exit statuses (README, "Exit status") ------------------------ */

#define EXIT_OK     0           /* the game ended (quit, or end of input) */
#define EXIT_USAGE  1           /* bad option or operand */
#define EXIT_STORY  2           /* story could not be loaded */
#define EXIT_FATAL  3           /* fatal error while running */

/* ---- header ------------------------------------------------------ */

#define H_VERSION      0x00
#define H_FLAGS1       0x01
#define H_RELEASE      0x02
#define H_HIGH_BASE    0x04
#define H_START_PC     0x06
#define H_DICTIONARY   0x08
#define H_OBJECTS      0x0A
#define H_GLOBALS      0x0C
#define H_STATIC_BASE  0x0E
#define H_FLAGS2       0x10
#define H_SERIAL       0x12
#define H_ABBREVS      0x18
#define H_FILE_LEN     0x1A
#define H_CHECKSUM     0x1C
#define H_INTERP_NUM   0x1E
#define H_INTERP_VER   0x1F
#define H_SCREEN_ROWS  0x20
#define H_SCREEN_COLS  0x21
#define H_SCREEN_W     0x22
#define H_SCREEN_H     0x24
#define H_FONT_W       0x26     /* V5: width at 0x26, height at 0x27 */
#define H_FONT_H       0x27
#define H_ROUTINES     0x28
#define H_STRINGS      0x2A
#define H_DEF_BG       0x2C
#define H_DEF_FG       0x2D
#define H_TERM_CHARS   0x2E
#define H_STD_REV      0x32
#define H_ALPHABET     0x34
#define H_EXTENSION    0x36

/* ---- memory (mem.c) ---------------------------------------------- */

#define PAGE_SHIFT 9
#define PAGE_SIZE  (1u << PAGE_SHIFT)
#define PAGE_MASK  (PAGE_SIZE - 1)
#define MAX_STORY  0x40000UL    /* V5: 256 KiB */
#define MAX_PAGES  (unsigned)(MAX_STORY >> PAGE_SHIFT)

extern zbyte version;
extern zbyte FAR *dyn;          /* resident pages, from address 0 */
extern unsigned long res_size;  /* bytes resident: whole pages */
extern unsigned long rb_limit;  /* resident bytes inside the story */
extern zword dyn_size;          /* static memory base: bytes writable */
extern unsigned long story_len; /* bytes in the story (header or file) */
extern unsigned cache_gen;      /* changes whenever a page is replaced */
extern int story_fd;

struct mem_stats {
    unsigned slots;             /* cache pages */
    unsigned long hits, misses;
};
extern struct mem_stats mem_stats;

/* Opens and checks STORY; on failure writes a message to ERR. */
int  mem_open(const char *path, unsigned cache_kb, unsigned undo_levels,
              char *err);
void mem_close(void);
/* The page holding address PAGE << PAGE_SHIFT; fatal past the story. */
zbyte FAR *mem_page(unsigned page);
zbyte mem_rb_slow(zaddr a);
/* Bytes of the story in PAGE: PAGE_SIZE, less in the last page. */
unsigned mem_page_len(unsigned page);
extern unsigned end_page;       /* the story's last page */
extern unsigned end_bias;       /* PAGE_SIZE less its bytes, often 0 */
/* Reloads dynamic memory from the story file (restart): 0 or -1. */
int  mem_reload_dynamic(void);
/* Reads LEN bytes of the original story at OFFSET into BUF. */
int  mem_read_original(unsigned long offset, zbyte *buf, unsigned len);
zword mem_checksum(void);

/* A byte anywhere in the story; a word at any address. */
#define RB(a)  ((zaddr)(a) < rb_limit ? dyn[(unsigned)(a)] : mem_rb_slow(a))
zword rw(zaddr a);

/* Dynamic memory, unchecked: callers have checked the address. */
#define DB(a)  (dyn[(zword)(a)])
#define DW(a)  ((zword)(dyn[(zword)(a)] << 8 | dyn[(zword)((a) + 1)]))

void wb(zword a, zbyte v);      /* checked writes to dynamic memory */
/* Story-controlled ranges, checked with 32-bit arithmetic before any
 * address is narrowed to 16 bits: fatal unless A..A+LEN-1 is in
 * dynamic memory (to be written), or below $10000 (to be read). */
void mem_need_dyn(zaddr a, zaddr len, const char *what);
void mem_need_bytes(zaddr a, zaddr len, const char *what);
void ww(zword a, zword v);

extern void FAR *undo_block;    /* allocated by mem_open, or NULL */
extern unsigned undo_slots;     /* levels of undo it holds */
extern unsigned undo_paras;     /* paragraphs per level */

/* ---- VM (vm.c) --------------------------------------------------- */

#define STACK_WORDS 2048        /* evaluation stack and locals */
#define MAX_FRAMES  128

struct frame {
    zaddr ret_pc;
    zword base;                 /* stack index of local 1 */
    zbyte nlocals;
    zbyte store;                /* variable for the result */
    zbyte flags;
    zbyte args;                 /* bit n: argument n + 1 supplied */
};
#define FR_DISCARD   1          /* call_*n: no result */
#define FR_INTERRUPT 2          /* return to C (an interrupt routine) */

extern zword zstack[STACK_WORDS];
extern unsigned sp;             /* next free stack word */
extern struct frame frames[MAX_FRAMES];
extern unsigned nframes;        /* routine frames, not counting main */

extern zaddr pc;
extern int vm_quit;             /* set by quit, or at end of input */

void vm_init(void);             /* header fields, stack, PC */
void vm_header(void);           /* the interpreter's header fields */
zaddr vm_op_pc(void);           /* the current instruction */
void vm_restart(void);
void vm_run(void);              /* until quit */
/* Calls a routine from C (interrupt): its result. */
zword vm_call_interrupt(zword packed);
void vm_set_pc(zaddr a);
zaddr unpack_routine(zword p);
zaddr unpack_string(zword p);

void fatal(const char *msg);
void fatal_addr(const char *msg, zaddr a);
void warn(const char *msg);

extern zword rnd_seed_option;   /* -s: 0 for none */
extern int   rnd_fixed;

/* ---- save files and undo (save.c) ------------------------------- */

/* GRSAVE and the story's directory: the save directory (once, at startup) */
void  save_init(const char *story);
int   save_game(zaddr resume);  /* 1 saved, 0 failed */
int   restore_game(zaddr *resume);      /* 1 restored, 0 unchanged */
int   save_undo(zaddr resume);
int   restore_undo(zaddr *resume);
void  undo_clear(void);                 /* restart, restore from a file */
zword save_aux(zword table, zword bytes, zword name);
zword restore_aux(zword table, zword bytes, zword name);

/* ---- objects (obj.c) --------------------------------------------- */

zword obj_parent(zword o);
zword obj_sibling(zword o);
zword obj_child(zword o);
int   obj_attr(zword o, zword a);
void  obj_set_attr(zword o, zword a, int on);
void  obj_insert(zword o, zword dest);
void  obj_remove(zword o);
zword obj_name(zword o);        /* address of the short name string */
zword prop_get(zword o, zword p);
void  prop_put(zword o, zword p, zword v);
zword prop_addr(zword o, zword p);
zword prop_len(zword a);
zword prop_next(zword o, zword p);

/* ---- text (text.c) ----------------------------------------------- */

/* Prints the Z-string at A; the address after it. */
zaddr text_print(zaddr a);
/* Encodes N ZSCII characters into dictionary form (4 or 6 bytes). */
void  text_encode(const zbyte *zs, int n, zbyte *out);
void  text_tokenise(zword text, zword parse, zword dict, int skip);
zword text_unicode(zword zscii);        /* ZSCII to Unicode */
zword text_from_unicode(zword u);       /* Unicode to ZSCII, or 0 */
zbyte text_cp437(zword zscii);          /* printable ZSCII to CP437 */
zword text_from_cp437(zbyte c);         /* typed CP437 to ZSCII, or 0 */
void  text_init(void);

/* ---- output and input (io.c) ------------------------------------- */

void out_char(zword zscii);
void out_str(const char *s);    /* ASCII from C, all active streams */
void out_num(int n);
void out_stream(int n, zword table);    /* output_stream */
void out_flush(void);
int  out_to_memory(void);       /* stream 3 active */
void in_stream(int n);          /* input_stream */

/* read (sread/aread); the terminator (V5) */
zword io_read(zword text, zword parse, zword time, zword routine);
zword io_read_char(zword time, zword routine);
void  io_status_line(void);     /* V3 */
/* Asks for a file name; 0 if none was given. */
int   io_ask_filename(const char *prompt, const char *def, char *buf,
                      unsigned size);
void  io_beep(void);
void  io_close(void);

/* ---- screen (screen.c) ------------------------------------------- */

struct scr_opts {
    int stream;                 /* plain text on standard output */
    int force_mono;
    int width;                  /* stream mode: wrap column, 0 none */
    const char *keys;           /* screen mode: keystroke script */
    const char *dump;           /* screen mode: dump cells at exit */
};

int  scr_open(const struct scr_opts *o);
void scr_start(void);           /* after the story is loaded */
void scr_close(void);
int  scr_is_stream(void);
void scr_beep(void);
int  scr_rows(void);
int  scr_cols(void);
int  scr_colour_ok(void);
void scr_char(zword zscii);     /* current window */
void scr_flush(void);
void scr_split(int lines);
void scr_set_window(int w);
int  scr_window(void);
void scr_erase_window(int w);
void scr_erase_line(void);
void scr_set_cursor(int row, int col);  /* 1-based, upper window */
void scr_get_cursor(int *row, int *col);
void scr_style(int s);
void scr_colour(int fg, int bg);
void scr_buffer_mode(int on);
void scr_status(const char *name, int a, int b, int time_game);
/*
 * Line input into BUF (ZSCII, lower case), at most MAX characters, the
 * first LEN already there and shown.  Returns the terminating ZSCII
 * code (13 for Enter), 0 on timeout with the routine asking to stop,
 * or -1 at end of input.  TIMEOUT is in tenths of a second, 0 none;
 * TICK is called at each timeout and returns non-zero to stop.
 */
int  scr_read_line(zbyte *buf, int max, int *len, unsigned timeout,
                   int (*tick)(void), const zbyte *terms);
int  scr_read_char(unsigned timeout, int (*tick)(void));
void scr_more_reset(void);
void scr_message(const char *s);        /* interpreter text */

#endif
