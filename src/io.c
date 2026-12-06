/*
 * io.c - output streams, input streams, read and read_char
 *
 * Standard 7 (output streams) and 10 (input).  Stream 1 is the screen,
 * 2 the transcript (a text file, started by the game setting bit 0 of
 * Flags 2), 3 nested tables in memory, 4 a record of commands typed;
 * input stream 1 plays commands back from a file.
 */

#include <string.h>

#include "zm.h"

static int screen_on = 1;

/* stream 2 */
static int tr_fd = -1;
static int tr_on;               /* as of the last check of Flags 2 */
static char tr_line[140];
static int tr_len;

/* stream 3 */
#define MEM_DEPTH 16
static zword mem_table[MEM_DEPTH];
static zword mem_count[MEM_DEPTH];
static int mem_depth;

/* stream 4 and input stream 1 */
static int rec_fd = -1;
static int play_fd = -1;

/* capture of output into a C buffer (status line) */
static char *cap_buf;
static int cap_len, cap_max;

extern char story_base[];      /* z16.c: story name without extension */

/* ---- files of lines ---------------------------------------------- */

static void write_line(int fd, const char *s, int n)
{
    if (n > 0)
        os_write(fd, s, (unsigned)n);
    os_write(fd, "\r\n", 2);
}

/* ---- transcript -------------------------------------------------- */

static void tr_flush_line(void)
{
    if (tr_fd >= 0)
        write_line(tr_fd, tr_line, tr_len);
    tr_len = 0;
}

static void tr_start(void)
{
    char name[80], def[16];

    strcpy(def, story_base);
    strcat(def, ".TXT");
    if (!io_ask_filename("Transcript file name", def, name, sizeof name) ||
        (tr_fd = os_open(name, OS_CREATE)) < 0) {
        scr_message("[Cannot start the transcript.]\r");
        DB(H_FLAGS2 + 1) &= (zbyte)~1;
        tr_on = 0;
        return;
    }
    tr_len = 0;
}

static void tr_stop(void)
{
    if (tr_fd >= 0) {
        if (tr_len > 0)
            tr_flush_line();
        os_close(tr_fd);
    }
    tr_fd = -1;
}

/* The game starts and stops the transcript through Flags 2 bit 0. */
static void tr_check(void)
{
    int want = DB(H_FLAGS2 + 1) & 1;

    if (want == tr_on)
        return;
    tr_on = want;
    if (want)
        tr_start();
    else
        tr_stop();
}

static void tr_char(zword z)
{
    if (z == 13) {
        tr_flush_line();
        return;
    }
    if (tr_len >= (int)sizeof tr_line)
        tr_flush_line();
    tr_line[tr_len++] = (char)text_cp437(z);
}

/* ---- output ------------------------------------------------------ */

int out_to_memory(void)
{
    return mem_depth > 0;
}

void out_char(zword z)
{
    if (z == 0)                 /* Standard 3.8.2.1: prints nothing */
        return;
    if (cap_buf) {
        if (cap_len < cap_max && z != 13)
            cap_buf[cap_len++] = (char)text_cp437(z);
        return;
    }
    if (mem_depth > 0) {
        zaddr at = (zaddr)mem_table[mem_depth - 1] + 2
                   + mem_count[mem_depth - 1]++;
        if (at >= dyn_size)     /* no 16-bit wrap into the header */
            fatal_addr("output stream 3 table overflows dynamic memory",
                       at);
        DB(at) = (zbyte)(z == 10 ? 13 : z);
        return;
    }
    if (z == 10)
        z = 13;
    if (z != 13 && z < 32)
        return;
    if ((z > 126 && z < 155) || z > 251)
        return;
    if (screen_on)
        scr_char(z);
    tr_check();
    if (tr_on && tr_fd >= 0 && scr_window() == 0)
        tr_char(z);
}

void out_str(const char *s)
{
    while (*s)
        out_char((zbyte)*s++);
}

void out_num(int n)
{
    char buf[8];
    unsigned u = n < 0 ? (unsigned)-n : (unsigned)n;
    int i = 7;

    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (n < 0)
        buf[--i] = '-';
    out_str(buf + i);
}

void out_flush(void)
{
    scr_flush();
}

void out_stream(int n, zword table)
{
    switch (n) {
    case 1: screen_on = 1; break;
    case -1: screen_on = 0; break;
    case 2: DB(H_FLAGS2 + 1) |= 1; tr_check(); break;
    case -2: DB(H_FLAGS2 + 1) &= (zbyte)~1; tr_check(); break;
    case 3:
        if (mem_depth >= MEM_DEPTH)
            fatal("output stream 3 nested too deeply");
        mem_need_dyn(table, 2, "output stream 3 table outside dynamic memory");
        mem_table[mem_depth] = table;
        mem_count[mem_depth] = 0;
        mem_depth++;
        break;
    case -3:
        if (mem_depth > 0) {
            mem_depth--;
            ww(mem_table[mem_depth], mem_count[mem_depth]);
        }
        break;
    case 4:
        if (rec_fd < 0) {
            char name[80], def[16];
            strcpy(def, story_base);
            strcat(def, ".REC");
            if (io_ask_filename("Record file name", def, name, sizeof name))
                rec_fd = os_open(name, OS_CREATE);
        }
        break;
    case -4:
        if (rec_fd >= 0)
            os_close(rec_fd);
        rec_fd = -1;
        break;
    }
}

void in_stream(int n)
{
    if (n == 1 && play_fd < 0) {
        char name[80], def[16];
        strcpy(def, story_base);
        strcat(def, ".REC");
        if (io_ask_filename("Playback file name", def, name, sizeof name))
            play_fd = os_open(name, OS_RDONLY);
    } else if (n == 0 && play_fd >= 0) {
        os_close(play_fd);
        play_fd = -1;
    }
}

void io_close(void)
{
    tr_stop();
    if (rec_fd >= 0)
        os_close(rec_fd);
    if (play_fd >= 0)
        os_close(play_fd);
    rec_fd = play_fd = -1;
}

void io_beep(void)
{
    scr_beep();
}

/* ---- status line (V3) -------------------------------------------- */

void io_status_line(void)
{
    char name[80];
    zword loc = DW(DW(H_GLOBALS));
    zword g = DW(H_GLOBALS);

    cap_buf = name;
    cap_len = 0;
    cap_max = sizeof name - 1;
    if (loc != 0)
        text_print(obj_name(loc));
    cap_buf = 0;
    name[cap_len] = '\0';
    scr_status(name, (short)DW(g + 2), (short)DW(g + 4),
               (DB(H_FLAGS1) & 0x02) != 0);
}

/* ---- input ------------------------------------------------------- */

#define INPUT_MAX 255           /* the most a text buffer holds */

static zword tick_routine;

static int tick(void)
{
    zword r = vm_call_interrupt(tick_routine);
    out_flush();
    return r != 0 || vm_quit;
}

/* A line from the playback file, or -1 at its end. */
static int play_line(zbyte *buf, int max, int *len)
{
    char c;
    int n = *len;

    for (;;) {
        unsigned got = os_read(play_fd, &c, 1);
        if (got != 1) {
            os_close(play_fd);
            play_fd = -1;
            if (n == *len)
                return -1;
            break;
        }
        if (c == '\r')
            continue;
        if (c == '\n')
            break;
        if (n < max && (zbyte)c >= 32)
            buf[n++] = (zbyte)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    *len = n;
    return 13;
}

zword io_read(zword text, zword parse, zword time, zword routine)
{
    static zbyte terms[32];
    static zbyte buf[INPUT_MAX];  /* static: off the small C stack */
    int max, len = 0, t, i;

    out_flush();
    /* The buffer's capacity is a byte (V3: less one for the
     * terminating zero), so up to 255 characters; both lengths are
     * clamped before anything is copied. */
    if (version == 3) {
        max = RB(text) - 1;
    } else {
        max = RB(text);
        len = RB((zword)(text + 1));
    }
    if (max < 0)
        max = 0;
    if (max > INPUT_MAX)
        max = INPUT_MAX;
    mem_need_dyn(text, version == 3 ? 1 : 2, "text buffer outside dynamic memory");
    if (len > max)
        len = 0;                /* bad preloaded input: ignored */
    if (len > 0)
        mem_need_dyn(text, (zaddr)len + 2, "text buffer outside dynamic memory");
    for (i = 0; i < len; i++)
        buf[i] = DB((zaddr)text + 2 + i);

    terms[0] = 0;
    if (version >= 5 && DW(H_TERM_CHARS) != 0) {
        zword a = DW(H_TERM_CHARS);
        for (i = 0; i < (int)sizeof terms - 1; i++) {
            terms[i] = RB((zword)(a + i));
            if (terms[i] == 0)
                break;
        }
        terms[sizeof terms - 1] = 0;
    }

    tick_routine = routine;
    t = -1;
    if (play_fd >= 0) {
        int start = len;
        t = play_line(buf, max, &len);
        if (t == 13) {          /* show it as if typed */
            for (i = start; i < len; i++)
                scr_char(buf[i]);
            scr_char(13);
        }
    }
    if (t < 0)
        t = scr_read_line(buf, max, &len, routine ? time : 0,
                          routine ? tick : 0, terms);
    if (t < 0) {                /* end of input: the session ends */
        vm_quit = 1;
        return 13;
    }
    if (vm_quit)
        return 0;

    for (i = 0; i < len; i++)
        if (buf[i] >= 'A' && buf[i] <= 'Z')
            buf[i] = (zbyte)(buf[i] + 32);
    /* V3: text+1 .. text+1+len (the zero); V5: the length, then text */
    mem_need_dyn(text, (zaddr)len + 2, "text buffer outside dynamic memory");
    if (version == 3) {
        for (i = 0; i < len; i++)
            DB((zaddr)text + 1 + i) = buf[i];
        DB((zaddr)text + 1 + len) = 0;
    } else {
        DB((zaddr)text + 1) = (zbyte)len;
        for (i = 0; i < len; i++)
            DB((zaddr)text + 2 + i) = buf[i];
    }

    if (t == 13) {
        if (rec_fd >= 0) {
            static char line[INPUT_MAX];
            for (i = 0; i < len; i++)
                line[i] = (char)text_cp437(buf[i]);
            write_line(rec_fd, line, len);
        }
        tr_check();
        if (tr_on && tr_fd >= 0) {
            for (i = 0; i < len; i++)
                tr_char(buf[i]);
            tr_char(13);
        }
    }
    if (parse != 0 && t != 0)
        text_tokenise(text, parse, 0, 0);
    return (zword)t;
}

zword io_read_char(zword time, zword routine)
{
    int c;

    out_flush();
    tick_routine = routine;
    c = scr_read_char(routine ? time : 0, routine ? tick : 0);
    if (c < 0) {
        vm_quit = 1;
        return 13;
    }
    return (zword)c;
}

int io_ask_filename(const char *prompt, const char *def, char *buf,
                    unsigned size)
{
    zbyte z[80];
    int len = 0, t, i;

    out_flush();
    if (scr_window() != 0)
        scr_set_window(0);
    scr_message(prompt);
    scr_message(" [");
    scr_message(def);
    scr_message("]: ");
    t = scr_read_line(z, (int)(size - 1 < sizeof z ? size - 1 : sizeof z),
                      &len, 0, 0, 0);
    if (t < 0) {
        vm_quit = 1;
        return 0;
    }
    while (len > 0 && z[len - 1] == ' ')
        len--;
    for (i = 0; i < len && z[i] == ' '; i++)
        ;
    if (i == len) {
        strcpy(buf, def);
    } else {
        int k = 0;
        for (; i < len && k < (int)size - 1; i++)
            buf[k++] = (char)z[i];
        buf[k] = '\0';
    }
    return 1;
}
