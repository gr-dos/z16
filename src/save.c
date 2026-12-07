/*
 * save.c - Quetzal save files, undo, auxiliary save/restore
 *
 * Saves are Quetzal 1.4 IFZS files (IFhd, CMem, Stks).  A save (and
 * an auxiliary file) is written to a new temporary file in the
 * target's directory, created exclusively under a unique 8.3 name, and
 * replaces the target only once it is complete and closed: the old
 * file is renamed to a backup, the new one renamed into place, and the
 * backup deleted; if the second rename fails the backup is renamed
 * back, and if even that fails both files are kept and named.  So a
 * full disk, a write, close or rename error never loses the old file.
 * A restore checks the whole file (story identity, memory size, frames
 * and stack bounds) before changing anything, then applies it in a
 * second pass; a file that fails the checks leaves the game as it was.
 */

#include <stdlib.h>
#include <string.h>

#include "zm.h"

extern char story_base[];
void vm_header(void);

#define V3 (version == 3)

static char save_name[80];      /* the last name used, the next default */

/* A save and a restore never run at once, so they share the file
 * buffer and the page of the story's original dynamic memory (CMem is
 * the XOR of the two). */
static zbyte iobuf[512];
static zbyte orig[PAGE_SIZE];

/* ---- buffered output --------------------------------------------- */

static int wfd;
static unsigned wn;
static int werr;
static unsigned long wpos;

static void w_flush(void)
{
    if (wn && !werr && os_write(wfd, iobuf, wn) != wn)
        werr = 1;
    wn = 0;
}

static void w_byte(int b)
{
    iobuf[wn++] = (zbyte)b;
    wpos++;
    if (wn == sizeof iobuf)
        w_flush();
}

static void w_word(zword v)
{
    w_byte(v >> 8);
    w_byte(v & 0xFF);
}

static void w_long(unsigned long v)
{
    w_word((zword)(v >> 16));
    w_word((zword)v);
}

static void w_id(const char *id)
{
    int i;
    for (i = 0; i < 4; i++)
        w_byte(id[i]);
}

/* Writes the 4-byte length LEN at file offset AT. */
static void w_patch(unsigned long at, unsigned long len)
{
    zbyte b[4];

    w_flush();
    b[0] = (zbyte)(len >> 24);
    b[1] = (zbyte)(len >> 16);
    b[2] = (zbyte)(len >> 8);
    b[3] = (zbyte)len;
    if (werr || os_seek(wfd, at) != 0 || os_write(wfd, b, 4) != 4 ||
        os_seek(wfd, wpos) != 0)
        werr = 1;
}

/* ---- buffered input ---------------------------------------------- */

static int rfd;
static unsigned rn, rp;
static unsigned long rpos, rlimit;      /* file offset, chunk end */
static int r_err;               /* a read failed, or the file ended early */

static int r_seek(unsigned long pos, unsigned long limit)
{
    rn = rp = 0;
    rpos = pos;
    rlimit = limit;
    r_err = 0;
    return os_seek(rfd, pos);
}

/* The next byte of the chunk; -1 at its end, or on an error (r_err). */
static int r_byte(void)
{
    if (rpos >= rlimit)
        return -1;
    if (rp >= rn) {
        rn = os_read(rfd, iobuf, sizeof iobuf);
        rp = 0;
        if (rn == 0 || rn == OS_IOERR) {
            rn = 0;
            r_err = 1;
            return -1;
        }
    }
    rpos++;
    return iobuf[rp++];
}

static long r_word(void)
{
    int a = r_byte(), b = r_byte();
    return (a < 0 || b < 0) ? -1L : (long)(a << 8 | b);
}

/* ---- file names -------------------------------------------------- */

#define NAME_MAX_LEN 80         /* path buffers, with the zero */

static int is_sep(char c)
{
    return c == '\\' || c == '/';
}

/* Length of NAME's directory part (up to its last \, / or :). */
static unsigned dir_len(const char *name)
{
    unsigned i, dir = 0;

    for (i = 0; name[i]; i++)
        if (is_sep(name[i]) || name[i] == ':')
            dir = i + 1;
    return dir;
}

/*
 * GRSAVE, the GR-DOS convention for a save directory: each game saves
 * in a subdirectory of it named after the directory its story file is
 * in, so GRSAVE=D:\SAVES and C:\GAMES\ZORK123\ZORK1.Z3 save to
 * D:\SAVES\ZORK123\ZORK1.SAV (and ZORK2.Z3 beside it to ZORK2.SAV).
 * Default and bare names (no drive or directory) go there, and the
 * directories are created on a save; a name with a drive or directory
 * is used as typed.  Unset or empty, saves go where they always did.
 */
#define GR_OFF  0               /* GRSAVE unset or empty */
#define GR_ON   1
#define GR_ROOT 2               /* the story's directory has no name */
#define GR_LONG 3               /* GRSAVE\GAME\ too long for a path */
#define GR_FAIL 4               /* the story's directory not found */

static int gr_state;
static char gr_dir[NAME_MAX_LEN];       /* GRSAVE\GAME\, with GR_ON */

/* OUT := the directory name S[0..N) as DOS keeps it: upper case, cut
 * to 8.3 (DOS ignores the rest of a longer name typed in a path). */
static void dos_name(const char *s, unsigned n, char *out)
{
    unsigned i, k = 0, part = 0, ext = 0;

    for (i = 0; i < n; i++) {
        char c = s[i];
        if (c == '.' && !ext) {
            ext = 1;
            part = 0;
            out[k++] = '.';
        } else if (part < (ext ? 3u : 8u)) {
            out[k++] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
            part++;
        }
    }
    if (k > 0 && out[k - 1] == '.')
        k--;
    out[k] = '\0';
}

/*
 * OUT (13 bytes) := the name of the directory the story file STORY is
 * in: its path's directory part, taken from the current directory (of
 * its drive) unless it starts at a root, with . and .. followed; "" if
 * that is a root directory.  0, or -1 if it cannot be found (the
 * current directory unknown, too long a path, a name like "...").
 */
static int story_dir(const char *story, char *out)
{
    char path[NAME_MAX_LEN * 2];        /* once, at startup */
    const char *p = story, *end = story + dir_len(story);
    unsigned n, i;
    int drive = 0;

    out[0] = '\0';
    if (story[0] && story[1] == ':') {
        drive = (story[0] & ~0x20) - 'A' + 1;
        p += 2;
    }
    if (p < end && is_sep(*p))
        path[0] = '\0';
    else if (os_getcwd(drive, path, sizeof path) != 0)
        return -1;
    n = (unsigned)strlen(path);
    while (p < end) {
        const char *q = p;
        unsigned k;
        while (q < end && !is_sep(*q))
            q++;
        k = (unsigned)(q - p);
        if (k == 2 && p[0] == '.' && p[1] == '.') {
            while (n > 0 && !is_sep(path[n - 1]))
                n--;
            if (n > 0)
                n--;
        } else if (k > 0 && !(k == 1 && p[0] == '.')) {
            if (n + 1 + k >= sizeof path)
                return -1;
            if (n > 0)
                path[n++] = '\\';
            memcpy(path + n, p, k);
            n += k;
        }
        p = q < end ? q + 1 : q;
    }
    for (i = n; i > 0 && !is_sep(path[i - 1]); i--)
        ;
    dos_name(path + i, n - i, out);
    return out[0] == '.' ? -1 : 0;
}

void save_init(const char *story)
{
    const char *g = getenv("GRSAVE");
    char game[13];
    unsigned n, sep;

    gr_state = GR_OFF;
    if (g == 0)
        return;
    while (*g == ' ')           /* SET GRSAVE= D:\SAVES */
        g++;
    n = (unsigned)strlen(g);
    while (n > 0 && g[n - 1] == ' ')
        n--;
    if (n == 0)
        return;
    if (story_dir(story, game) != 0) {
        gr_state = GR_FAIL;
        return;
    }
    if (game[0] == '\0') {
        gr_state = GR_ROOT;
        return;
    }
    /* GRSAVE, a separator unless it ends in one or a drive's colon, the
     * game's directory, a separator, an 8.3 name and the zero: which
     * also leaves room for the temporary and backup names (side_name) */
    sep = !is_sep(g[n - 1]) && g[n - 1] != ':';
    if (n + sep + strlen(game) + 1 + 12 + 1 > NAME_MAX_LEN) {
        gr_state = GR_LONG;
        return;
    }
    memcpy(gr_dir, g, n);
    if (sep)
        gr_dir[n++] = OS_SEP[0];
    strcpy(gr_dir + n, game);
    strcat(gr_dir, OS_SEP);
    gr_state = GR_ON;
}

/* DEF := DEF in the GRSAVE directory, if it is used and the path fits
 * (NAME_MAX_LEN). */
static void gr_default(char *def)
{
    unsigned n = (unsigned)strlen(gr_dir);

    if (gr_state != GR_ON || n + strlen(def) >= NAME_MAX_LEN)
        return;
    memmove(def + n, def, strlen(def) + 1);
    memcpy(def, gr_dir, n);
}

/*
 * The file to use for NAME, typed or the default: a bare name in the
 * GRSAVE directory.  0 (with a message) if there is none.
 */
static int gr_place(char *name)
{
    unsigned n = (unsigned)strlen(gr_dir);

    if (gr_state == GR_OFF || gr_state == GR_ROOT || dir_len(name) != 0)
        return 1;
    if (gr_state == GR_LONG) {
        scr_message("[The GRSAVE directory name is too long.]\r");
        return 0;
    }
    if (gr_state == GR_FAIL) {  /* never the story's disk instead */
        scr_message("[GRSAVE: cannot find the story's directory;"
                    " give a drive or directory.]\r");
        return 0;
    }
    if (n + strlen(name) >= NAME_MAX_LEN) {     /* gr_default would not */
        scr_message("[The file name is too long.]\r");
        return 0;
    }
    gr_default(name);
    return 1;
}

/* Before asking for a file: says GRSAVE is not used, if so. */
static void gr_notice(void)
{
    if (gr_state == GR_ROOT)
        scr_message("[GRSAVE is not used: the story is in a root directory.]\r");
}

/* Creates the GRSAVE directory and the game's in it, if NAME is in
 * them and they are missing.  0 (with a message) on failure. */
static int gr_mkdirs(const char *name)
{
    char d[NAME_MAX_LEN];
    unsigned i;

    if (gr_state != GR_ON || strncmp(name, gr_dir, strlen(gr_dir)) != 0)
        return 1;
    strcpy(d, gr_dir);
    for (i = 1; d[i]; i++) {
        char c = d[i];
        if (!is_sep(c) || d[i - 1] == ':')
            continue;
        d[i] = '\0';
        if (!os_isdir(d) && os_mkdir(d) != 0 && !os_isdir(d)) {
            scr_message("[Save failed: cannot create the directory ");
            scr_message(d);
            scr_message(".]\r");
            return 0;
        }
        d[i] = c;
    }
    return 1;
}

static int ask(const char *prompt, const char *ext, char *name)
{
    char def[NAME_MAX_LEN];

    gr_notice();
    if (save_name[0]) {
        strcpy(def, save_name);
    } else {
        strcpy(def, story_base);
        strcat(def, ext);
        gr_default(def);
    }
    if (!io_ask_filename(prompt, def, name, NAME_MAX_LEN))
        return 0;
    return gr_place(name);
}

/* ---- replacing a file safely -------------------------------------- */

#define TRIES 100

/* OUT := NAME's directory, then PREFIX (4 letters), N in hex, ".$$$":
 * an 8.3 name.  0 if it would not fit. */
static int side_name(const char *name, const char *prefix, unsigned n,
                     char *out)
{
    static const char hex[] = "0123456789ABCDEF";
    unsigned dir = dir_len(name), i;

    if (dir + 13 > NAME_MAX_LEN)
        return 0;
    memcpy(out, name, dir);
    memcpy(out + dir, prefix, 4);
    for (i = 0; i < 4; i++)
        out[dir + 4 + i] = hex[(n >> (12 - 4 * i)) & 15];
    strcpy(out + dir + 8, ".$$$");
    return 1;
}

static void message2(const char *a, const char *b, const char *c)
{
    scr_message(a);
    scr_message(b);
    scr_message(c);
}

/*
 * Creates a new temporary file beside NAME, never an existing one: its
 * name in TMP, its handle returned, or -1 (with a message).  A name
 * that turns out to be another name for NAME itself (DOS truncates
 * names to 8.3) is skipped.
 */
static int temp_create(const char *name, char *tmp)
{
    int had = os_exists(name), fd;
    unsigned n;

    for (n = 0; n < TRIES; n++) {
        if (!side_name(name, "Z16S", n, tmp)) {
            scr_message("[The file name is too long.]\r");
            return -1;
        }
        if (os_exists(tmp))
            continue;
        fd = os_open(tmp, OS_CREATE_NEW);
        if (fd < 0)
            continue;
        if (!had && os_exists(name)) {  /* TMP is NAME */
            os_close(fd);
            os_remove(tmp);
            continue;
        }
        return fd;
    }
    scr_message("[Cannot create a temporary file.]\r");
    return -1;
}

/*
 * Closes FD, the complete new file TMP (WERR: a write failed), and puts
 * it in place of NAME, keeping the old NAME on any failure.  1 if NAME
 * is now the new file.
 */
static int replace_file(int fd, int werr, const char *tmp, const char *name)
{
    char bak[NAME_MAX_LEN];
    unsigned n;

    if (os_close(fd) != 0)
        werr = 1;
    if (werr) {
        os_remove(tmp);
        scr_message("[Save failed: disk full or write error.]\r");
        return 0;
    }
    if (!os_exists(name)) {
        if (os_rename(tmp, name) == 0)
            return 1;
        os_remove(tmp);
        scr_message("[Save failed: cannot rename the new file.]\r");
        return 0;
    }
    /* the old file becomes a backup, under a name not in use */
    for (n = 0; ; n++) {
        if (n == TRIES || !side_name(name, "Z16B", n, bak)) {
            os_remove(tmp);
            scr_message("[Save failed: cannot move the old file aside.]\r");
            return 0;
        }
        if (os_exists(bak))
            continue;
        if (os_rename(name, bak) == 0)
            break;
        if (!os_exists(bak)) {          /* not a name clash: give up */
            os_remove(tmp);
            scr_message("[Save failed: cannot move the old file aside.]\r");
            return 0;
        }
    }
    if (os_rename(tmp, name) != 0) {
        if (os_rename(bak, name) == 0) {
            os_remove(tmp);
            scr_message("[Save failed: cannot rename the new file.]\r");
        } else {                        /* keep both, and say where */
            message2("[Save failed: the old file is now ", bak, ",");
            message2(" the new one ", tmp, ".]\r");
        }
        return 0;
    }
    if (os_remove(bak) != 0)
        message2("[Saved; the old file is left as ", bak, ".]\r");
    return 1;
}

/* ---- save -------------------------------------------------------- */

static void w_cmem(void)
{
    unsigned long i;
    unsigned run = 0;

    for (i = 0; i < dyn_size; i++) {
        zbyte d;
        if ((i & PAGE_MASK) == 0) {
            unsigned n = dyn_size - i < PAGE_SIZE ? (unsigned)(dyn_size - i)
                                                  : PAGE_SIZE;
            if (mem_read_original(i, orig, n) != 0) {
                werr = 1;
                return;
            }
        }
        d = (zbyte)(DB(i) ^ orig[i & PAGE_MASK]);
        if (d == 0) {
            if (++run == 256) {
                w_byte(0);
                w_byte(255);
                run = 0;
            }
        } else {
            if (run) {
                w_byte(0);
                w_byte(run - 1);
                run = 0;
            }
            w_byte(d);
        }
    }
    /* trailing zeros are left out */
}

static void w_stks(void)
{
    unsigned i, j, end;

    /* the dummy frame of V1-5: the main routine's evaluation stack */
    end = nframes ? frames[0].base : sp;
    w_byte(0); w_byte(0); w_byte(0);
    w_byte(0); w_byte(0); w_byte(0);
    w_word((zword)end);
    for (j = 0; j < end; j++)
        w_word(zstack[j]);
    for (i = 0; i < nframes; i++) {
        struct frame *f = &frames[i];
        unsigned from = f->base + f->nlocals;
        end = i + 1 < nframes ? frames[i + 1].base : sp;
        w_byte((int)(f->ret_pc >> 16));
        w_byte((int)(f->ret_pc >> 8) & 0xFF);
        w_byte((int)f->ret_pc & 0xFF);
        w_byte(f->nlocals | ((f->flags & FR_DISCARD) ? 0x10 : 0));
        w_byte((f->flags & FR_DISCARD) ? 0 : f->store);
        w_byte(f->args);
        w_word((zword)(end - from));
        for (j = f->base; j < end; j++)
            w_word(zstack[j]);
    }
}

int save_game(zaddr resume)
{
    char name[NAME_MAX_LEN], tmp[NAME_MAX_LEN];
    unsigned long form_at, len_at, start;
    unsigned i;

    for (i = 0; i < nframes; i++)
        if (frames[i].flags & FR_INTERRUPT)
            return 0;           /* cannot be represented in Quetzal */
    if (!ask("Save to file", ".SAV", name) || !gr_mkdirs(name))
        return 0;
    wfd = temp_create(name, tmp);
    if (wfd < 0)
        return 0;
    wn = 0;
    werr = 0;
    wpos = 0;

    w_id("FORM");
    form_at = wpos;
    w_long(0);
    w_id("IFZS");

    w_id("IFhd");
    w_long(13);
    w_word(DW(H_RELEASE));
    for (i = 0; i < 6; i++)
        w_byte(DB(H_SERIAL + i));
    w_word(DW(H_CHECKSUM));
    w_byte((int)(resume >> 16));
    w_byte((int)(resume >> 8) & 0xFF);
    w_byte((int)resume & 0xFF);
    w_byte(0);                  /* pad to even length */

    w_id("CMem");
    len_at = wpos;
    w_long(0);
    start = wpos;
    w_cmem();
    w_patch(len_at, wpos - start);
    if ((wpos - start) & 1)
        w_byte(0);

    w_id("Stks");
    len_at = wpos;
    w_long(0);
    start = wpos;
    w_stks();
    w_patch(len_at, wpos - start);

    w_patch(form_at, wpos - 8);
    w_flush();
    if (!replace_file(wfd, werr, tmp, name))
        return 0;
    strcpy(save_name, name);
    return 1;
}

/* ---- restore ----------------------------------------------------- */

struct chunks {
    unsigned long mem_at, mem_len;
    int compressed;
    unsigned long stks_at, stks_len;
    zaddr pc;
};

static int fail(const char *why)
{
    scr_message("[Restore failed: ");
    scr_message(why);
    scr_message(".]\r");
    return 0;
}

static unsigned long be32(const zbyte *b)
{
    return (unsigned long)b[0] << 24 | (unsigned long)b[1] << 16 |
           (unsigned long)b[2] << 8 | b[3];
}

/*
 * Finds the chunks, checking the container: the FORM must fit in the
 * file, every chunk (and its pad byte, when its length is odd) in the
 * FORM, each required chunk must be there once.  Lengths are compared
 * with the space left, never added to a position first, so no length
 * can wrap.
 */
static int find_chunks(struct chunks *c)
{
    zbyte h[16];
    unsigned long fsize, form_end, pos, len, room;
    long n;
    int have_hd = 0;

    n = os_filesize(rfd);
    if (n < 12)
        return fail(n < 0 ? "cannot read the file" : "not a Quetzal save file");
    fsize = (unsigned long)n;
    if (r_seek(0, 12) != 0)
        return fail("cannot read the file");
    if (os_read(rfd, h, 12) != 12 || memcmp(h, "FORM", 4) != 0 ||
        memcmp(h + 8, "IFZS", 4) != 0)
        return fail("not a Quetzal save file");
    len = be32(h + 4);
    if (len < 4 || len > fsize - 8)
        return fail("the file is truncated or its length is wrong");
    form_end = 8 + len;
    c->mem_at = c->stks_at = 0;
    for (pos = 12; pos < form_end; pos += 8 + len + (len & 1)) {
        if (form_end - pos < 8)
            return fail("a chunk header is cut off");
        if (os_seek(rfd, pos) != 0 || os_read(rfd, h, 8) != 8)
            return fail("the file is truncated");
        len = be32(h + 4);
        room = form_end - pos - 8;
        if (len > room)
            return fail("a chunk runs past the end of the file");
        if ((len & 1) && len == room)
            return fail("an odd-length chunk has no pad byte");
        if (memcmp(h, "IFhd", 4) == 0) {
            zbyte d[13];
            int i;
            if (have_hd)
                return fail("there are two IFhd chunks");
            if (len != 13 || os_read(rfd, d, 13) != 13)
                return fail("the IFhd chunk is bad");
            if ((zword)(d[0] << 8 | d[1]) != DW(H_RELEASE) ||
                (zword)(d[8] << 8 | d[9]) != DW(H_CHECKSUM))
                return fail("it is for a different story");
            for (i = 0; i < 6; i++)
                if (d[2 + i] != DB(H_SERIAL + i))
                    return fail("it is for a different story");
            c->pc = (zaddr)d[10] << 16 | (zaddr)d[11] << 8 | d[12];
            have_hd = 1;
        } else if (memcmp(h, "CMem", 4) == 0 || memcmp(h, "UMem", 4) == 0) {
            if (c->mem_at)
                return fail("there are two memory chunks");
            c->mem_at = pos + 8;
            c->mem_len = len;
            c->compressed = h[0] == 'C';
        } else if (memcmp(h, "Stks", 4) == 0) {
            if (c->stks_at)
                return fail("there are two Stks chunks");
            c->stks_at = pos + 8;
            c->stks_len = len;
        }                       /* other chunks (ANNO, IntD...) are skipped */
    }
    if (!have_hd || c->mem_at == 0 || c->stks_at == 0)
        return fail("a chunk is missing");
    if (c->pc >= story_len)
        return fail("the saved PC is outside the story");
    return 1;
}

/* Decodes the memory chunk; with APPLY, into dynamic memory. */
static int do_mem(const struct chunks *c, int apply)
{
    unsigned long i = 0;
    int b;

    if (r_seek(c->mem_at, c->mem_at + c->mem_len) != 0)
        return fail("cannot read the file");
    if (!c->compressed && c->mem_len != dyn_size)
        return fail("the memory is the wrong size");
    while ((b = r_byte()) >= 0) {
        unsigned run = 1;
        zbyte d = (zbyte)b;
        if (c->compressed && b == 0) {
            int n = r_byte();
            if (n < 0)
                return fail("the memory chunk is truncated");
            run = (unsigned)n + 1;
        }
        if (i + run > dyn_size)
            return fail("the memory chunk is too long for the story");
        while (run--) {
            if (apply) {
                if ((i & PAGE_MASK) == 0 || i == 0) {
                    unsigned n = dyn_size - i < PAGE_SIZE
                                 ? (unsigned)(dyn_size - i) : PAGE_SIZE;
                    if (mem_read_original(i, orig, n) != 0)
                        return fail("cannot read the story");
                }
                DB(i) = c->compressed ? (zbyte)(orig[i & PAGE_MASK] ^ d) : d;
            }
            i++;
        }
    }
    if (r_err)
        return fail("the memory chunk is cut off");
    if (!c->compressed && i != dyn_size)
        return fail("the memory is the wrong size");
    if (apply && c->compressed) {       /* the rest is unchanged */
        for (; i < dyn_size; i++) {
            if ((i & PAGE_MASK) == 0) {
                unsigned n = dyn_size - i < PAGE_SIZE
                             ? (unsigned)(dyn_size - i) : PAGE_SIZE;
                if (mem_read_original(i, orig, n) != 0)
                    return fail("cannot read the story");
            }
            DB(i) = orig[i & PAGE_MASK];
        }
    }
    return 1;
}

/* Checks the stack chunk; with APPLY, loads it. */
static int do_stks(const struct chunks *c, int apply)
{
    unsigned n = 0, s = 0, j;
    int first = 1;

    if (r_seek(c->stks_at, c->stks_at + c->stks_len) != 0)
        return fail("cannot read the file");
    while (rpos < rlimit) {
        int b[6], k;
        long cnt;
        unsigned nl;
        for (k = 0; k < 6; k++)
            if ((b[k] = r_byte()) < 0)
                return fail("the stack chunk is truncated");
        cnt = r_word();
        if (cnt < 0)
            return fail("the stack chunk is truncated");
        nl = (unsigned)b[3] & 0x0F;
        if (first) {
            if (b[0] | b[1] | b[2] | nl)
                return fail("the first frame is not a V3/V5 dummy frame");
        } else {
            struct frame *f;
            zaddr ret = (zaddr)b[0] << 16 | (zaddr)b[1] << 8 | (zaddr)b[2];
            if (n >= MAX_FRAMES)
                return fail("too many frames for z16");
            if (ret >= story_len)
                return fail("a return address is outside the story");
            f = &frames[n];
            if (apply) {
                f->ret_pc = ret;
                f->nlocals = (zbyte)nl;
                f->flags = (b[3] & 0x10) ? FR_DISCARD : 0;
                f->store = (zbyte)b[4];
                f->args = (zbyte)b[5];
                f->base = (zword)s;
            }
            n++;
        }
        if (s + nl + (unsigned long)cnt > STACK_WORDS)
            return fail("the stack is too large for z16");
        for (j = 0; j < nl + (unsigned)cnt; j++) {
            long w = r_word();
            if (w < 0)
                return fail("the stack chunk is truncated");
            if (apply)
                zstack[s] = (zword)w;
            s++;
        }
        first = 0;
    }
    if (r_err)
        return fail("the stack chunk is cut off");
    if (first)
        return fail("the stack chunk is empty");
    if (apply) {
        nframes = n;
        sp = s;
    }
    return 1;
}

int restore_game(zaddr *resume)
{
    char name[NAME_MAX_LEN];
    struct chunks c;
    zbyte keep;
    int ok;

    if (!ask("Restore from file", ".SAV", name))
        return 0;
    rfd = os_open(name, OS_RDONLY);
    if (rfd < 0)
        return fail("cannot open the file");
    ok = find_chunks(&c) && do_mem(&c, 0) && do_stks(&c, 0);
    if (ok) {
        keep = DB(H_FLAGS2 + 1) & 0x03;
        ok = do_mem(&c, 1) && do_stks(&c, 1);
        if (!ok) {
            /* The first pass read and checked every byte, so only the
             * file failing to read the same way again (a disk error, a
             * floppy taken out) gets here, with the game half restored:
             * z16 stops (exit status 3) rather than play on with it. */
            os_close(rfd);
            fatal("save file became unreadable during restore");
        }
        DB(H_FLAGS2 + 1) = (zbyte)((DB(H_FLAGS2 + 1) & ~0x03) | keep);
        vm_header();
        undo_clear();
        *resume = c.pc;
        strcpy(save_name, name);
    }
    os_close(rfd);
    return ok;
}

/* ---- undo -------------------------------------------------------- */

/* A ring of undo_slots states; restoring takes the newest. */
struct undo_state {
    unsigned sp, nframes;
    zaddr pc;
};
#define MAX_UNDO 8
static struct undo_state undo_state[MAX_UNDO];
static unsigned undo_next, undo_count;

static void FAR *undo_part(unsigned slot, int which)
{
    unsigned p = slot * undo_paras;

    if (which >= 1)
        p += (unsigned)(((unsigned long)dyn_size + 15) >> 4);
    if (which >= 2)
        p += (unsigned)((sizeof zstack + 15) >> 4);
    return os_farseg(undo_block, p);
}

/* Forgets every undo state: after a restart or a restore from a file,
 * states from before must not come back. */
void undo_clear(void)
{
    undo_next = 0;
    undo_count = 0;
}

int save_undo(zaddr resume)
{
    unsigned s = undo_next;

    os_farcopy(undo_part(s, 0), dyn, dyn_size);
    os_farcopy(undo_part(s, 1), (void FAR *)zstack, sizeof zstack);
    os_farcopy(undo_part(s, 2), (void FAR *)frames, sizeof frames);
    undo_state[s].sp = sp;
    undo_state[s].nframes = nframes;
    undo_state[s].pc = resume;
    undo_next = (s + 1) % undo_slots;
    if (undo_count < undo_slots)
        undo_count++;
    return 1;
}

int restore_undo(zaddr *resume)
{
    zbyte keep;
    unsigned s;

    if (undo_count == 0)
        return 0;
    s = (undo_next + undo_slots - 1) % undo_slots;
    keep = DB(H_FLAGS2 + 1) & 0x03;
    os_farcopy(dyn, undo_part(s, 0), dyn_size);
    os_farcopy((void FAR *)zstack, undo_part(s, 1), sizeof zstack);
    os_farcopy((void FAR *)frames, undo_part(s, 2), sizeof frames);
    DB(H_FLAGS2 + 1) = (zbyte)((DB(H_FLAGS2 + 1) & ~0x03) | keep);
    vm_header();
    sp = undo_state[s].sp;
    nframes = undo_state[s].nframes;
    *resume = undo_state[s].pc;
    undo_next = s;              /* each state is restored once */
    undo_count--;
    return 1;
}

/* ---- auxiliary files (V5 save/restore with a table) -------------- */

static void aux_default(zword name, char *def)
{
    int n = name ? RB(name) : 0, i, k = 0;

    if (name)
        mem_need_bytes(name, (zaddr)n + 1, "file name past the end of memory");
    for (i = 0; i < n && k < 12; i++) {
        zbyte c = RB((zaddr)name + 1 + i);
        if (c > 32 && c < 127)
            def[k++] = (char)c;
    }
    def[k] = '\0';
    if (k == 0)
        strcpy(def, "Z16.AUX");
    else if (!strchr(def, '.'))
        strcat(def, ".AUX");
    gr_default(def);
}

zword save_aux(zword table, zword bytes, zword name)
{
    char def[NAME_MAX_LEN], fname[NAME_MAX_LEN], tmp[NAME_MAX_LEN];
    int fd;
    zword i;
    int bad = 0;

    mem_need_bytes(table, bytes, "save table past the end of memory");
    aux_default(name, def);
    gr_notice();
    if (!io_ask_filename("Save auxiliary file", def, fname, sizeof fname) ||
        !gr_place(fname) || !gr_mkdirs(fname))
        return 0;
    fd = temp_create(fname, tmp);
    if (fd < 0)
        return 0;
    for (i = 0; i < bytes && !bad; i++) {
        zbyte b = RB((zaddr)table + i);
        bad = os_write(fd, &b, 1) != 1;
    }
    return (zword)replace_file(fd, bad, tmp, fname);
}

zword restore_aux(zword table, zword bytes, zword name)
{
    char def[NAME_MAX_LEN], fname[NAME_MAX_LEN];
    int fd;
    zword i;
    zbyte b;

    mem_need_dyn(table, bytes, "restore table outside dynamic memory");
    aux_default(name, def);
    gr_notice();
    if (!io_ask_filename("Restore auxiliary file", def, fname, sizeof fname) ||
        !gr_place(fname))
        return 0;
    fd = os_open(fname, OS_RDONLY);
    if (fd < 0)
        return 0;
    for (i = 0; i < bytes; i++) {
        if (os_read(fd, &b, 1) != 1)
            break;
        DB((zaddr)table + i) = b;
    }
    os_close(fd);
    return i;
}
