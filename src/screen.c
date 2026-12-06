/*
 * screen.c - text windows on the PC text screen, and stream mode
 *
 * Screen mode (Standard 8): a V3 status line on row 0; an upper window
 * of SPLIT rows below it (V5: from row 0) that is never buffered or
 * scrolled; and the lower window, which word-wraps (buffer_mode),
 * scrolls, and stops with [MORE] after a screenful.  Cells are written
 * straight to video memory with PC attributes; colours are dropped in
 * monochrome, where styles become MDA attributes.
 *
 * Stream mode: lower-window text on standard output, wrapped at a fixed
 * width, and lines from standard input; the upper window and status
 * line are not shown.  Used when input is redirected (scripted play).
 */

#include <string.h>

#include "zm.h"

#define MAXCOLS 132


static int stream_mode;
static int rows = 25, cols = 80, mono, colour_ok;
static int width;               /* stream mode wrap column */
static int top;                 /* first row of the upper window */
static int split;               /* upper window rows */
static int win;                 /* 0 lower, 1 upper */
static int lrow, lcol, urow, ucol;
static int style;               /* 1 reverse, 2 bold, 4 italic, 8 fixed */
static int fg = 9, bg = 2;      /* Z colours */
static int buffering = 1;
static int more_lines;          /* lines scrolled since input */
static unsigned long outputs;   /* characters shown (redraw after tick) */

static zbyte wbuf[MAXCOLS];     /* the word being buffered */
static zbyte wattr[MAXCOLS];
static int wlen;

static int keys_fd = -1;        /* -k script */
static zbyte keys_buf[128];
static unsigned keys_len, keys_pos;
static const char *dump_path;

/* ---- attributes -------------------------------------------------- */

/* Z colours 2..12 as PC foreground colours. */
static const zbyte pc_fg[13] = { 7, 7, 0, 4, 2, 14, 1, 5, 3, 7, 7, 8, 8 };
/* ... and backgrounds, 0..7 only: CGA cannot turn off blinking. */
static const zbyte pc_bg[13] = { 0, 0, 0, 4, 2, 6, 1, 5, 3, 7, 7, 7, 0 };

static int attr_of(int s)
{
    int f, b;

    if (mono || !colour_ok) {
        if (s & 1)
            return (s & 2) ? 0x78 : 0x70;
        if (mono && (s & 4))
            return (s & 2) ? 0x09 : 0x01;
        return (s & 2) ? 0x0F : 0x07;
    }
    f = pc_fg[fg];
    b = pc_bg[bg];
    if (s & 2)
        f |= 8;
    if (s & 1) {
        int t = f & 7;
        f = b | (f & 8);
        b = t;
    }
    return b << 4 | f;
}

static int erase_attr(void)
{
    if (mono || !colour_ok)
        return 0x07;
    return pc_bg[bg] << 4 | pc_fg[fg];
}

/* ---- stream mode ------------------------------------------------- */

static char line[MAXCOLS + 2];
static int llen;                /* characters in line */
static int lspace = -1;         /* index of the last space */

static void stream_newline(void)
{
    line[llen++] = '\n';
    os_out(line, (unsigned)llen);
    llen = 0;
    lspace = -1;
}

static void stream_char(zword z)
{
    if (z == 13) {
        stream_newline();
        return;
    }
    line[llen] = (char)text_cp437(z);
    if (z == ' ')
        lspace = llen;
    llen++;
    if (width > 0 && llen > width) {
        if (lspace >= 0) {      /* break at the last space */
            int rest = llen - lspace - 1;
            char tail[MAXCOLS + 2];
            memcpy(tail, line + lspace + 1, (unsigned)rest);
            llen = lspace;
            while (llen > 0 && line[llen - 1] == ' ')
                llen--;
            stream_newline();
            memcpy(line, tail, (unsigned)rest);
            llen = rest;
        } else {
            char c = line[--llen];
            stream_newline();
            line[llen++] = c;
        }
    } else if (llen >= MAXCOLS) {
        stream_newline();
    }
}

static void stream_flush(void)
{
    if (llen > 0) {
        os_out(line, (unsigned)llen);
        llen = 0;
        lspace = -1;
    }
}

/* ---- keys -------------------------------------------------------- */

/* The next key, -1 on timeout, OS_KEY_EOF at the end of the script. */
static int get_key(unsigned long ticks)
{
    if (keys_fd >= 0) {
        if (keys_pos >= keys_len) {
            unsigned n = os_read(keys_fd, keys_buf, sizeof keys_buf);
            if (n == 0 || n == OS_IOERR) {
                os_close(keys_fd);
                keys_fd = -2;   /* exhausted: the session ends */
                return OS_KEY_EOF;
            }
            keys_len = n;
            keys_pos = 0;
        }
        {
            int c = keys_buf[keys_pos++];
            if (c == '\r')
                return get_key(ticks);
            if (c == 0x01)      /* ^A: the timer runs out here */
                return ticks ? -1 : get_key(ticks);
            if (c == '\n')
                return '\r';
            if (c == 0x1B && keys_pos < keys_len)   /* ESC n: extended key */
                return OS_KEY(keys_buf[keys_pos++]);
            return c;
        }
    }
    if (keys_fd == -2)
        return OS_KEY_EOF;
    return os_key(ticks);
}

static unsigned long tenths_to_ticks(unsigned t)
{
    return ((unsigned long)t * 182 + 99) / 100;
}

/* A key as a ZSCII input code (Standard 10.7), or 0 for none. */
static zword key_zscii(int k)
{
    if (k == '\r')
        return 13;
    if (k == 8)
        return 8;
    if (k == 27)
        return 27;
    if (k < 0x100)
        return text_from_cp437((zbyte)k);
    switch (k & 0xFF) {
    case 0x48: return 129;      /* cursor up, down, left, right */
    case 0x50: return 130;
    case 0x4B: return 131;
    case 0x4D: return 132;
    case 0x53: return 8;        /* Delete */
    case 0x85: return 143;      /* F11, F12 */
    case 0x86: return 144;
    }
    if ((k & 0xFF) >= 0x3B && (k & 0xFF) <= 0x44)
        return (zword)(133 + (k & 0xFF) - 0x3B);    /* F1..F10 */
    return 0;
}

/* ---- screen mode output ------------------------------------------ */

static int lower_top(void)
{
    return top + split;
}

static void show_cursor(void)
{
    if (win == 1)
        os_scr_cursor(urow < rows ? urow : rows - 1, ucol < cols ? ucol : cols - 1);
    else
        os_scr_cursor(lrow, lcol < cols ? lcol : cols - 1);
}

static void more_prompt(void)
{
    static const char msg[] = "[MORE]";
    int i, k;

    if (keys_fd != -1)          /* scripted: never wait */
        return;
    for (i = 0; msg[i]; i++)
        os_scr_put(lrow, i, msg[i], attr_of(1));
    os_scr_cursor(lrow, i);
    k = get_key(0);
    for (i = 0; msg[i]; i++)
        os_scr_put(lrow, i, ' ', erase_attr());
    if (k == OS_KEY_EOF)
        keys_fd = -2;
}

static void lower_newline(void)
{
    lcol = 0;
    if (lrow < rows - 1) {
        lrow++;
    } else {
        os_scr_scroll(lower_top(), rows - 1, erase_attr());
        if (++more_lines >= rows - lower_top() - 1) {
            more_prompt();
            more_lines = 0;
        }
    }
}

static void lower_put(zbyte ch, int attr)
{
    if (lcol >= cols)
        lower_newline();
    os_scr_put(lrow, lcol++, ch, attr);
    outputs++;
}

static void flush_word(void)
{
    int i;

    if (wlen == 0)
        return;
    if (lcol + wlen > cols && lcol > 0)
        lower_newline();
    for (i = 0; i < wlen; i++)
        lower_put(wbuf[i], wattr[i]);
    wlen = 0;
}

static void upper_char(zword z)
{
    if (z == 13) {
        urow++;
        ucol = 0;
        return;
    }
    if (ucol >= cols) {
        urow++;
        ucol = 0;
    }
    if (urow >= top && urow < lower_top())
        os_scr_put(urow, ucol, text_cp437(z), attr_of(style));
    ucol++;
    outputs++;
}

static void lower_char(zword z)
{
    if (z == 13) {
        flush_word();
        lower_newline();
        return;
    }
    if (!buffering) {
        lower_put(text_cp437(z), attr_of(style));
        return;
    }
    if (z == ' ') {
        flush_word();
        if (lcol >= cols)
            lower_newline();    /* the space ends the line */
        else
            lower_put(' ', attr_of(style));
        return;
    }
    wbuf[wlen] = text_cp437(z);
    wattr[wlen] = (zbyte)attr_of(style);
    if (++wlen >= cols)
        flush_word();
}

/* ---- the interface ----------------------------------------------- */

int scr_open(const struct scr_opts *o)
{
    struct os_screen s;

    stream_mode = o->stream;
    width = o->width;
    dump_path = o->dump;
    if (stream_mode) {
        rows = 255;             /* "infinite" height: no [MORE] */
        cols = width > 0 && width <= MAXCOLS ? width : 80;
        colour_ok = 0;
        return 0;
    }
    if (o->keys) {
        keys_fd = os_open(o->keys, OS_RDONLY);
        if (keys_fd < 0)
            return -2;
    }
    if (os_scr_open(&s, o->force_mono) != 0)
        return -1;
    rows = s.rows;
    cols = s.cols > MAXCOLS ? MAXCOLS : s.cols;
    mono = s.mono;
    colour_ok = !mono;
    return 0;
}

/* After the story is loaded: the first screen. */
void scr_start(void)
{
    top = version == 3 ? 1 : 0;
    split = 0;
    win = 0;
    style = 0;
    fg = 9;
    bg = 2;
    if (stream_mode)
        return;
    os_scr_fill(0, 0, rows - 1, cols - 1, erase_attr());
    lrow = version == 3 ? rows - 1 : 0;
    lcol = 0;
    urow = top;
    ucol = 0;
    show_cursor();
}

static void dump_screen(void)
{
    int fd, r, c;
    zbyte buf[2 * MAXCOLS];

    fd = os_open(dump_path, OS_CREATE);
    if (fd < 0)
        return;
    for (r = 0; r < rows; r++) {
        for (c = 0; c < cols; c++) {
            int cell = os_scr_get(r, c);
            buf[2 * c] = (zbyte)cell;
            buf[2 * c + 1] = (zbyte)(cell >> 8);
        }
        os_write(fd, buf, (unsigned)(2 * cols));
    }
    os_close(fd);
}

void scr_close(void)
{
    if (stream_mode) {
        stream_flush();
        return;
    }
    flush_word();
    if (dump_path)
        dump_screen();
    os_scr_scroll(0, rows - 1, 0x07);
    os_scr_cursor(rows - 1, 0);
    os_scr_close();
}

int scr_rows(void) { return stream_mode ? 255 : rows; }
int scr_cols(void) { return cols; }
int scr_colour_ok(void) { return colour_ok; }
int scr_is_stream(void) { return stream_mode; }
int scr_window(void) { return win; }

void scr_char(zword z)
{
    if (stream_mode) {
        if (win == 0)
            stream_char(z);
        return;
    }
    if (win == 1)
        upper_char(z);
    else
        lower_char(z);
}

void scr_flush(void)
{
    if (stream_mode)
        return;
    flush_word();
    show_cursor();
}

void scr_split(int n)
{
    if (n < 0)
        n = 0;
    if (n > rows - top - 1)
        n = rows - top - 1;
    split = n;
    if (stream_mode)
        return;
    flush_word();
    if (version == 3 && n > 0)
        os_scr_fill(top, 0, top + n - 1, cols - 1, erase_attr());
    if (lrow < lower_top()) {
        lrow = lower_top();
        lcol = 0;
    }
    if (urow >= lower_top() || urow < top) {
        urow = top;
        ucol = 0;
    }
}

void scr_set_window(int w)
{
    if (!stream_mode)
        flush_word();
    win = w ? 1 : 0;
    if (win) {
        urow = top;
        ucol = 0;
    }
}

void scr_erase_window(int w)
{
    int ea = erase_attr();

    if (stream_mode) {
        if (w == -1)
            split = 0;
        return;
    }
    flush_word();
    if (w == -1 || w == -2) {
        if (w == -1) {
            split = 0;
            win = 0;
        }
        os_scr_fill(top, 0, rows - 1, cols - 1, ea);
        if (version == 3)
            os_scr_fill(0, 0, 0, cols - 1, ea);
        urow = top;
        ucol = 0;
        lrow = version == 3 ? rows - 1 : lower_top();
        lcol = 0;
    } else if (w == 0) {
        os_scr_fill(lower_top(), 0, rows - 1, cols - 1, ea);
        lrow = version == 3 ? rows - 1 : lower_top();
        lcol = 0;
    } else if (w == 1 && split > 0) {
        os_scr_fill(top, 0, lower_top() - 1, cols - 1, ea);
        urow = top;
        ucol = 0;
    }
    more_lines = 0;
}

void scr_erase_line(void)
{
    if (stream_mode)
        return;
    flush_word();
    if (win == 1) {
        if (urow >= top && urow < lower_top() && ucol < cols)
            os_scr_fill(urow, ucol, urow, cols - 1, erase_attr());
    } else if (lcol < cols) {
        os_scr_fill(lrow, lcol, lrow, cols - 1, erase_attr());
    }
}

void scr_set_cursor(int row, int col)
{
    if (win != 1 || row < 1 || col < 1)
        return;                 /* the lower window's cursor is ours */
    urow = top + row - 1;
    ucol = col - 1;
    if (ucol >= cols)
        ucol = cols - 1;
}

void scr_get_cursor(int *row, int *col)
{
    if (win == 1) {
        *row = urow - top + 1;
        *col = ucol + 1;
    } else {
        *row = lrow - top + 1;
        *col = lcol + 1;
    }
}

void scr_style(int s)
{
    /* Buffered characters keep the attribute they were printed with. */
    if (s == 0)
        style = 0;
    else
        style |= s & 15;
}

void scr_colour(int f, int b)
{
    if (f == 1)
        f = 9;
    if (b == 1)
        b = 2;
    if (f >= 2 && f <= 12)
        fg = f;
    if (b >= 2 && b <= 12)
        bg = b;
}

void scr_buffer_mode(int on)
{
    if (!stream_mode)
        flush_word();
    buffering = on != 0;
}

void scr_more_reset(void)
{
    more_lines = 0;
}

/* The V3 status line: NAME on the left, score and moves or the time on
 * the right, in reverse video. */
void scr_status(const char *name, int a, int b, int time_game)
{
    char right[40], num[8];
    int i, n, ra;

    if (stream_mode)
        return;
    if (time_game) {
        int h = a % 12 == 0 ? 12 : a % 12;
        strcpy(right, "Time: ");
        n = (int)strlen(right);
        if (h >= 10)
            right[n++] = (char)('0' + h / 10);
        right[n++] = (char)('0' + h % 10);
        right[n++] = ':';
        right[n++] = (char)('0' + (b / 10) % 10);
        right[n++] = (char)('0' + b % 10);
        strcpy(right + n, a >= 12 ? " pm" : " am");
    } else {
        int k;
        strcpy(right, "Score: ");
        for (k = 0; k < 2; k++) {
            int v = k == 0 ? a : b;
            unsigned u = v < 0 ? (unsigned)-v : (unsigned)v;
            int j = 7;
            num[j] = '\0';
            do {
                num[--j] = (char)('0' + u % 10);
                u /= 10;
            } while (u);
            if (v < 0)
                num[--j] = '-';
            strcat(right, num + j);
            if (k == 0)
                strcat(right, "  Moves: ");
        }
    }
    ra = attr_of(1);
    os_scr_fill(0, 0, 0, cols - 1, ra);
    n = (int)strlen(right);
    for (i = 0; name[i] && i + 1 < cols - n - 2; i++)
        os_scr_put(0, i + 1, (zbyte)name[i], ra);
    for (i = 0; i < n; i++)
        os_scr_put(0, cols - n - 1 + i, right[i], ra);
}

/* Interpreter text in the lower window (prompts and messages). */
void scr_message(const char *s)
{
    while (*s)
        scr_char((zbyte)*s++);
    scr_flush();
    if (stream_mode)
        stream_flush();
}

/* ---- input ------------------------------------------------------- */

#define HISTORY 8
static zbyte history[HISTORY][MAXCOLS];
static int hist_len[HISTORY];
static int hist_next, hist_count;

static void redraw(const zbyte *buf, int start, int n, int old)
{
    int i, a = attr_of(style);

    for (i = 0; i < n; i++)
        os_scr_put(lrow, start + i, text_cp437(buf[i]), a);
    for (; i < old; i++)
        os_scr_put(lrow, start + i, ' ', erase_attr());
    os_scr_cursor(lrow, start + n);
}

static int stream_read(zbyte *buf, int max, int *len)
{
    char tmp[MAXCOLS + 2];
    int n, i, k = *len;

    stream_flush();
    n = os_getline(tmp, sizeof tmp);
    if (n < 0)
        return -1;
    os_out(tmp, (unsigned)n);           /* echo: transcripts read well */
    os_out("\n", 1);
    for (i = 0; i < n && k < max; i++) {
        zword z = text_from_cp437((zbyte)tmp[i]);
        if (z)
            buf[k++] = (zbyte)z;
    }
    *len = k;
    return 13;
}

int scr_read_line(zbyte *buf, int max, int *len, unsigned timeout,
                  int (*tick)(void), const zbyte *terms)
{
    int start, n = *len, hist = -1;
    unsigned long ticks = timeout ? tenths_to_ticks(timeout) : 0;

    if (stream_mode)
        return stream_read(buf, max, len);

    flush_word();
    more_lines = 0;
    start = lcol - n;
    if (start < 0)
        start = 0;
    if (max > cols - start - 1)
        max = cols - start - 1;
    if (n > max)
        n = max;
    os_scr_cursor(lrow, start + n);

    for (;;) {
        int k = get_key(ticks), old = n;
        zword z;

        if (k == OS_KEY_EOF) {
            *len = n;
            return -1;
        }
        if (k == -1) {                  /* timeout */
            unsigned long before = outputs;
            if (tick && tick()) {
                *len = n;
                return 0;
            }
            if (outputs != before) {    /* the routine printed */
                flush_word();
                if (lcol + n >= cols)
                    lower_newline();
                start = lcol;
                redraw(buf, start, n, 0);
            }
            continue;
        }
        z = key_zscii(k);
        if (z == 13) {
            int h = hist_next;
            lcol = start + n;
            lower_newline();
            if (n > 0) {
                memcpy(history[h], buf, (unsigned)n);
                hist_len[h] = n;
                hist_next = (h + 1) % HISTORY;
                if (hist_count < HISTORY)
                    hist_count++;
            }
            *len = n;
            return 13;
        }
        if (z == 8) {
            if (n > 0)
                n--;
        } else if (z == 27) {
            n = 0;
        } else if ((z == 129 || z == 130) && hist_count > 0 &&
                   !(terms && memchr(terms, z, strlen((const char *)terms)))) {
            if (z == 129)
                hist = hist < hist_count - 1 ? hist + 1 : hist;
            else
                hist = hist > 0 ? hist - 1 : -1;
            if (hist < 0) {
                n = 0;
            } else {
                int h = (hist_next - 1 - hist + 2 * HISTORY) % HISTORY;
                n = hist_len[h] < max ? hist_len[h] : max;
                memcpy(buf, history[h], (unsigned)n);
            }
        } else if (z >= 129 && terms) {
            const zbyte *t;
            for (t = terms; *t; t++)
                if (*t == z || (*t == 255 && z <= 154))
                    break;
            if (*t) {
                lcol = start + n;
                *len = n;
                return z;
            }
        } else if ((z >= 32 && z < 127) || (z >= 155 && z <= 251)) {
            if (n < max) {
                if (z >= 'A' && z <= 'Z')
                    z += 32;
                buf[n++] = (zbyte)z;
            }
        }
        redraw(buf, start, n, old);
        lcol = start + n;
    }
}

int scr_read_char(unsigned timeout, int (*tick)(void))
{
    unsigned long ticks = timeout ? tenths_to_ticks(timeout) : 0;

    if (stream_mode) {
        char tmp[MAXCOLS + 2];
        stream_flush();
        if (os_getline(tmp, sizeof tmp) < 0)
            return -1;
        return tmp[0] ? text_from_cp437((zbyte)tmp[0]) : 13;
    }
    flush_word();
    more_lines = 0;
    show_cursor();
    for (;;) {
        int k = get_key(ticks);
        zword z;
        if (k == OS_KEY_EOF)
            return -1;
        if (k == -1) {
            if (tick && tick())
                return 0;
            show_cursor();
            continue;
        }
        z = key_zscii(k);
        if (z)
            return z;
    }
}

void scr_beep(void)
{
    if (!stream_mode)
        os_beep();
}
