/*
 * save.c - Quetzal save files, undo, auxiliary save/restore
 *
 * Saves are Quetzal 1.4 IFZS files (IFhd, CMem, Stks).  A save is
 * written to a temporary file in the target's directory and renamed
 * over the target only once complete, so a full disk never destroys an
 * existing save.  A restore checks the whole file (story identity,
 * memory size, frames and stack bounds) before changing anything, then
 * applies it in a second pass; a file that fails the checks leaves the
 * game as it was.
 */

#include <string.h>

#include "zm.h"

extern char story_base[];
void vm_header(void);

#define V3 (version == 3)

static char save_name[80];      /* the last name used, the next default */

/* ---- buffered output --------------------------------------------- */

static int wfd;
static zbyte wbuf[512];
static unsigned wn;
static int werr;
static unsigned long wpos;

static void w_flush(void)
{
    if (wn && !werr && os_write(wfd, wbuf, wn) != wn)
        werr = 1;
    wn = 0;
}

static void w_byte(int b)
{
    wbuf[wn++] = (zbyte)b;
    wpos++;
    if (wn == sizeof wbuf)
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
static zbyte rbuf[512];
static unsigned rn, rp;
static unsigned long rpos, rlimit;      /* file offset, chunk end */

static int r_seek(unsigned long pos, unsigned long limit)
{
    rn = rp = 0;
    rpos = pos;
    rlimit = limit;
    return os_seek(rfd, pos);
}

static int r_byte(void)
{
    if (rpos >= rlimit)
        return -1;
    if (rp >= rn) {
        rn = os_read(rfd, rbuf, sizeof rbuf);
        rp = 0;
        if (rn == 0 || rn == OS_IOERR) {
            rn = 0;
            return -1;
        }
    }
    rpos++;
    return rbuf[rp++];
}

static long r_word(void)
{
    int a = r_byte(), b = r_byte();
    return (a < 0 || b < 0) ? -1L : (long)(a << 8 | b);
}

/* ---- file names -------------------------------------------------- */

static int ask(const char *prompt, const char *ext, char *name)
{
    char def[80];

    if (save_name[0]) {
        strcpy(def, save_name);
    } else {
        strcpy(def, story_base);
        strcat(def, ext);
    }
    if (!io_ask_filename(prompt, def, name, 80))
        return 0;
    return 1;
}

/* The temporary file beside NAME. */
static void temp_name(const char *name, char *tmp)
{
    int i, dir = 0;

    for (i = 0; name[i]; i++)
        if (name[i] == '\\' || name[i] == '/' || name[i] == ':')
            dir = i + 1;
    memcpy(tmp, name, (unsigned)dir);
    strcpy(tmp + dir, "Z16SAVE.$$$");
}

/* ---- save -------------------------------------------------------- */

static void w_cmem(void)
{
    static zbyte orig[PAGE_SIZE];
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
    char name[80], tmp[80];
    unsigned long form_at, len_at, start;
    unsigned i;

    for (i = 0; i < nframes; i++)
        if (frames[i].flags & FR_INTERRUPT)
            return 0;           /* cannot be represented in Quetzal */
    if (!ask("Save to file", ".SAV", name))
        return 0;
    temp_name(name, tmp);
    wfd = os_open(tmp, OS_CREATE);
    if (wfd < 0) {
        scr_message("[Cannot create the save file.]\r");
        return 0;
    }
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
    os_close(wfd);
    if (werr) {
        os_remove(tmp);
        scr_message("[Save failed: disk full or write error.]\r");
        return 0;
    }
    if (os_exists(name) && os_remove(name) != 0) {
        os_remove(tmp);
        scr_message("[Cannot replace the old save file.]\r");
        return 0;
    }
    if (os_rename(tmp, name) != 0) {
        scr_message("[Cannot rename the save file.]\r");
        return 0;
    }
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

static int find_chunks(struct chunks *c)
{
    zbyte h[16];
    unsigned long form_len, pos, len;
    int have_hd = 0;

    if (r_seek(0, 12) != 0)
        return fail("cannot read the file");
    if (os_read(rfd, h, 12) != 12 || memcmp(h, "FORM", 4) != 0 ||
        memcmp(h + 8, "IFZS", 4) != 0)
        return fail("not a Quetzal save file");
    form_len = (unsigned long)h[4] << 24 | (unsigned long)h[5] << 16 |
               (unsigned)h[6] << 8 | h[7];
    c->mem_at = c->stks_at = 0;
    for (pos = 12; pos + 8 <= form_len + 8; pos += 8 + len + (len & 1)) {
        if (os_seek(rfd, pos) != 0 || os_read(rfd, h, 8) != 8)
            return fail("the file is truncated");
        len = (unsigned long)h[4] << 24 | (unsigned long)h[5] << 16 |
              (unsigned)h[6] << 8 | h[7];
        if (memcmp(h, "IFhd", 4) == 0) {
            zbyte d[13];
            int i;
            if (len < 13 || os_read(rfd, d, 13) != 13)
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
            c->mem_at = pos + 8;
            c->mem_len = len;
            c->compressed = h[0] == 'C';
        } else if (memcmp(h, "Stks", 4) == 0) {
            c->stks_at = pos + 8;
            c->stks_len = len;
        }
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
    static zbyte orig[PAGE_SIZE];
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
            return fail("the memory is the wrong size");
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
    char name[80];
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
            /* Only a read error between the passes can get here. */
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
}

zword save_aux(zword table, zword bytes, zword name)
{
    char def[16], fname[80], tmp[80];
    int fd;
    zword i;
    int bad = 0;

    mem_need_bytes(table, bytes, "save table past the end of memory");
    aux_default(name, def);
    if (!io_ask_filename("Save auxiliary file", def, fname, sizeof fname))
        return 0;
    temp_name(fname, tmp);
    fd = os_open(tmp, OS_CREATE);
    if (fd < 0)
        return 0;
    for (i = 0; i < bytes && !bad; i++) {
        zbyte b = RB((zaddr)table + i);
        bad = os_write(fd, &b, 1) != 1;
    }
    os_close(fd);
    if (bad || (os_exists(fname) && os_remove(fname) != 0) ||
        os_rename(tmp, fname) != 0) {
        os_remove(tmp);
        return 0;
    }
    return 1;
}

zword restore_aux(zword table, zword bytes, zword name)
{
    char def[16], fname[80];
    int fd;
    zword i;
    zbyte b;

    mem_need_dyn(table, bytes, "restore table outside dynamic memory");
    aux_default(name, def);
    if (!io_ask_filename("Restore auxiliary file", def, fname, sizeof fname))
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
