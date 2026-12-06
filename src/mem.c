/*
 * mem.c - story file loading, resident dynamic memory, page cache
 *
 * The story's dynamic memory (below the static memory base), rounded
 * up to whole PAGE_SIZE pages, is read into one far block and stays
 * resident: it is the only memory the game can write.  Every other byte
 * is immutable and is read on demand through a cache of PAGE_SIZE-byte
 * slots in a second far block, filled from the open story file and
 * replaced least recently used first.  A story whose pages all fit is
 * read once and never touches the disk again.
 *
 * Nothing assumes the story fits in 64 KiB: addresses are 32 bits, and
 * each slot is at offset 0 of its own paragraph, so a pointer to a page
 * never wraps.
 */

#include <string.h>

#include "zm.h"

zbyte version;
zbyte FAR *dyn;
unsigned long res_size;
zword dyn_size;
unsigned long story_len;
unsigned long rb_limit;
unsigned end_page, end_bias;
unsigned cache_gen;
int story_fd = -1;
struct mem_stats mem_stats;

static unsigned res_pages;      /* pages of dyn */
static unsigned story_pages;
static zbyte FAR *slot_base;    /* nslots pages */
static unsigned nslots;
static short page_slot[MAX_PAGES];      /* -1: not cached */
static short slot_page[MAX_PAGES];      /* -1: empty */
static unsigned slot_stamp[MAX_PAGES];
static unsigned stamp;

void FAR *undo_block;           /* save.c: undo states, or NULL */
unsigned undo_slots;            /* how many */
unsigned undo_paras;            /* paragraphs in each */

#define MIN_SLOTS 8             /* 4 KiB: below this the game crawls */

static void say(char *err, const char *a, const char *b)
{
    strcpy(err, a);
    if (b)
        strcat(err, b);
}

static zword hw(const zbyte *h, int a)
{
    return (zword)(h[a] << 8 | h[a + 1]);
}

static int read_at(unsigned long off, void FAR *buf, unsigned n)
{
    if (os_seek(story_fd, off) != 0)
        return -1;
    return os_read(story_fd, buf, n) == n ? 0 : -1;
}

/* Reads COUNT bytes from offset 0 into dyn, a page at a time. */
static int read_dynamic(unsigned long count)
{
    unsigned long off;

    for (off = 0; off < count; off += PAGE_SIZE) {
        unsigned n = count - off < PAGE_SIZE ? (unsigned)(count - off)
                                             : PAGE_SIZE;
        if (read_at(off, os_farseg(dyn, (unsigned)(off >> 4)), n) != 0)
            return -1;
    }
    return 0;
}

int mem_open(const char *path, unsigned cache_kb, unsigned undo_levels,
             char *err)
{
    zbyte h[64];
    long flen;
    unsigned long hlen, resident;
    zword start, globals, objects, dict, high;
    unsigned want, i;

    story_fd = os_open(path, OS_RDONLY);
    if (story_fd < 0) {
        say(err, "cannot open story file ", path);
        return -1;
    }
    flen = os_filesize(story_fd);
    if (flen < 0) {
        say(err, "cannot read story file ", path);
        return -1;
    }
    if (flen < 64 || read_at(0, h, 64) != 0) {
        say(err, "story file is too short: ", path);
        return -1;
    }
    version = h[H_VERSION];
    if (version == 6) {
        say(err, "Version 6 (graphical) stories are not supported", 0);
        return -1;
    }
    if (version != 3 && version != 5) {
        static char msg[] = "unsupported Z-machine version ?"
                            " (z16 plays versions 3 and 5)";
        if (version >= 1 && version <= 8)
            *strchr(msg, '?') = (char)('0' + version);
        else
            strcpy(msg, "not a Z-machine story file");
        say(err, msg, 0);
        return -1;
    }

    hlen = (unsigned long)hw(h, H_FILE_LEN) * (version == 3 ? 2 : 4);
    if (hlen == 0)
        hlen = (unsigned long)flen;     /* very old stories leave it 0 */
    if (hlen > (unsigned long)flen) {
        say(err, "story file is truncated: ", path);
        return -1;
    }
    if (hlen > (version == 3 ? 0x20000UL : MAX_STORY) || hlen < 64) {
        say(err, "story file length in header is invalid", 0);
        return -1;
    }
    story_len = hlen;

    dyn_size = hw(h, H_STATIC_BASE);
    high = hw(h, H_HIGH_BASE);
    start = hw(h, H_START_PC);
    globals = hw(h, H_GLOBALS);
    objects = hw(h, H_OBJECTS);
    dict = hw(h, H_DICTIONARY);
    if (dyn_size < 64 || dyn_size > story_len) {
        say(err, "static memory base in header is invalid", 0);
        return -1;
    }
    if (globals < 64 || (unsigned long)globals + 480 > dyn_size ||
        objects < 64 || objects >= dyn_size) {
        say(err, "global or object table is outside dynamic memory", 0);
        return -1;
    }
    if (start >= story_len || dict >= story_len || high > story_len) {
        say(err, "header addresses lie outside the story file", 0);
        return -1;
    }

    story_pages = (unsigned)((story_len + PAGE_SIZE - 1) >> PAGE_SHIFT);
    end_page = story_pages - 1;
    end_bias = PAGE_SIZE - mem_page_len(end_page);
    res_pages = (unsigned)(((unsigned long)dyn_size + PAGE_SIZE - 1)
                           >> PAGE_SHIFT);
    res_size = (unsigned long)res_pages << PAGE_SHIFT;
    dyn = os_faralloc(res_size);
    if (dyn == 0) {
        say(err, "not enough memory for the story's dynamic memory", 0);
        return -1;
    }
    resident = res_size < story_len ? res_size : story_len;
    rb_limit = resident;        /* the zero padding is not readable */
    if (resident < res_size)
        os_farset(os_farseg(dyn, (unsigned)(resident >> 4)), 0,
                  (unsigned)(res_size - resident));
    if (read_dynamic(resident) != 0) {
        say(err, "error reading story file ", path);
        return -1;
    }

    for (i = 0; i < MAX_PAGES; i++) {
        page_slot[i] = -1;
        slot_page[i] = -1;
    }
    want = story_pages - res_pages;     /* every page: all fit */
    if (cache_kb < 1024 && want > cache_kb * 2u)
        want = cache_kb * 2u;
    if (want < MIN_SLOTS && story_pages - res_pages > want)
        want = story_pages - res_pages < MIN_SLOTS
               ? story_pages - res_pages : MIN_SLOTS;
    while (want != 0) {
        slot_base = os_faralloc((unsigned long)want << PAGE_SHIFT);
        if (slot_base)
            break;
        if (want <= MIN_SLOTS || want / 2 < MIN_SLOTS) {
            if (want <= MIN_SLOTS) {
                say(err, "not enough memory for the story cache", 0);
                return -1;
            }
            want = MIN_SLOTS;
        } else {
            want /= 2;
        }
    }
    nslots = want;
    mem_stats.slots = nslots;

    /* Undo: as many of the levels asked for as memory allows. */
    undo_paras = (unsigned)(((unsigned long)dyn_size + 15) >> 4)
                 + (unsigned)((sizeof zstack + 15) >> 4)
                 + (unsigned)((sizeof frames + 15) >> 4);
    for (undo_slots = undo_levels; undo_slots > 0; undo_slots--) {
        undo_block = os_faralloc((unsigned long)undo_paras * 16 * undo_slots);
        if (undo_block)
            break;
    }
    return 0;
}

void mem_close(void)
{
    if (story_fd >= 0)
        os_close(story_fd);
    story_fd = -1;
}

zbyte FAR *mem_page(unsigned page)
{
    int s;
    unsigned i, best;
    unsigned long off;
    unsigned n;

    if (page < res_pages)
        return os_farseg(dyn, page << (PAGE_SHIFT - 4));
    if (page >= story_pages)
        fatal_addr("read past the end of the story",
                   (zaddr)page << PAGE_SHIFT);
    s = page_slot[page];
    if (s >= 0) {
        mem_stats.hits++;
        if (++stamp == 0) {
            for (i = 0; i < nslots; i++)
                slot_stamp[i] = 0;
            stamp = 1;
        }
        slot_stamp[s] = stamp;
        return os_farseg(slot_base, (unsigned)s << (PAGE_SHIFT - 4));
    }

    /* Miss: an empty slot, else the least recently used. */
    mem_stats.misses++;
    best = 0;
    for (i = 0; i < nslots; i++) {
        if (slot_page[i] < 0) {
            best = i;
            break;
        }
        if (slot_stamp[i] < slot_stamp[best])
            best = i;
    }
    if (slot_page[best] >= 0)
        page_slot[slot_page[best]] = -1;
    slot_page[best] = -1;
    cache_gen++;

    off = (unsigned long)page << PAGE_SHIFT;
    n = story_len - off < PAGE_SIZE ? (unsigned)(story_len - off)
                                    : PAGE_SIZE;
    {
        zbyte FAR *p = os_farseg(slot_base, best << (PAGE_SHIFT - 4));
        if (read_at(off, p, n) != 0 && read_at(off, p, n) != 0)
            fatal_addr("error reading the story file", off);
        if (n < PAGE_SIZE)
            os_farset(p + n, 0, PAGE_SIZE - n);
    }
    slot_page[best] = (short)page;
    page_slot[page] = (short)best;
    slot_stamp[best] = ++stamp;
    return os_farseg(slot_base, best << (PAGE_SHIFT - 4));
}

static unsigned last_page = 0xFFFF;
static unsigned last_gen;
static zbyte FAR *last_ptr;

zbyte mem_rb_slow(zaddr a)
{
    unsigned page;

    if (a >= story_len)
        fatal_addr("read past the end of the story", a);
    page = (unsigned)(a >> PAGE_SHIFT);
    if (page != last_page || last_gen != cache_gen) {
        last_ptr = mem_page(page);
        last_page = page;
        last_gen = cache_gen;
    }
    return last_ptr[(unsigned)a & PAGE_MASK];
}

unsigned mem_page_len(unsigned page)
{
    unsigned long off = (unsigned long)page << PAGE_SHIFT;

    if (off >= story_len)
        return 0;
    return story_len - off < PAGE_SIZE ? (unsigned)(story_len - off)
                                       : PAGE_SIZE;
}

zword rw(zaddr a)
{
    if (a + 1 < rb_limit)
        return DW(a);
    return (zword)(RB(a) << 8 | RB(a + 1));
}

void mem_need_dyn(zaddr a, zaddr len, const char *what)
{
    if (a + len > dyn_size)
        fatal_addr(what, a);
}

void mem_need_bytes(zaddr a, zaddr len, const char *what)
{
    if (a + len > 0x10000UL || a + len > story_len)
        fatal_addr(what, a);
}

void wb(zword a, zbyte v)
{
    if (a >= dyn_size)
        fatal_addr("write outside dynamic memory", a);
    dyn[a] = v;
}

void ww(zword a, zword v)
{
    if ((unsigned long)a + 1 >= dyn_size)
        fatal_addr("write outside dynamic memory", a);
    dyn[a] = (zbyte)(v >> 8);
    dyn[a + 1] = (zbyte)v;
}

int mem_reload_dynamic(void)
{
    return read_dynamic(dyn_size);
}

int mem_read_original(unsigned long offset, zbyte *buf, unsigned len)
{
    return read_at(offset, buf, len);
}

/* The sum of the story's bytes from 0x40, read from the file. */
zword mem_checksum(void)
{
    static zbyte buf[PAGE_SIZE];
    unsigned long off = 0x40;
    unsigned sum = 0;

    while (off < story_len) {
        unsigned n = story_len - off < PAGE_SIZE ? (unsigned)(story_len - off)
                                                 : PAGE_SIZE;
        unsigned i;
        if (read_at(off, buf, n) != 0)
            return (zword)~sum;         /* cannot match */
        for (i = 0; i < n; i++)
            sum += buf[i];
        off += n;
    }
    return (zword)sum;
}
