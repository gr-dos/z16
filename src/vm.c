/*
 * vm.c - instruction decoding and execution, V3 and V5
 *
 * Z-machine Standard 1.0, sections 4 (instructions), 5 (routines), 6
 * (stack and variables) and 14-15 (opcodes).  Version-specific
 * opcodes are dispatched on the story's version; an opcode the version
 * does not have is a fatal error.
 */

#include "zm.h"

zword zstack[STACK_WORDS];
unsigned sp;
struct frame frames[MAX_FRAMES];
unsigned nframes;
zaddr pc;
int vm_quit;

static zword globals;           /* address of global variable 16 */
static zword *locals;           /* local 1 of the current routine */
static unsigned nlocals;
static unsigned stack_floor;    /* lowest poppable stack word */

/*
 * The PC as a page pointer and offset, revalidated when the cache
 * replaces a page (cache_gen).  In the story's last page, which it
 * may not fill, pointer and offset are both shifted by pc_bias bytes
 * so that the story's last byte is at offset PAGE_SIZE - 1: FETCH
 * keeps comparing with a constant (cheap on an 8086), and stepping
 * past the end of the story is stepping past the page, into
 * fetch_slow, which reports it.
 */
static zbyte FAR *pc_ptr;
static unsigned pc_page, pc_off, pc_gen, pc_bias;

static zword op[8];             /* operands */
static int nops;
static unsigned op_page, op_off; /* where the current instruction is */

static zword interrupt_value;

/* The bias of PAGE: 0 unless it is a partly filled last page. */
static unsigned page_bias(unsigned page)
{
    return page == end_page ? end_bias : 0;
}

static zaddr cur_pc(void)
{
    return ((zaddr)pc_page << PAGE_SHIFT) + pc_off - pc_bias;
}

void vm_set_pc(zaddr a)
{
    if (a >= story_len)
        fatal_addr("jump past the end of the story", a);
    pc_page = (unsigned)(a >> PAGE_SHIFT);
    pc_off = (unsigned)a & PAGE_MASK;
    pc_ptr = mem_page(pc_page);
    pc_gen = cache_gen;
    pc_bias = 0;
    if (pc_page == end_page && end_bias != 0) {
        pc_bias = end_bias;
        pc_ptr = (zbyte FAR *)os_farback(pc_ptr, end_bias);
        pc_off += end_bias;
    }
}

/*
 * PC += OFF - 2, as branches and jumps do.  Most land on the same
 * cache page, which needs no 32-bit arithmetic and no cache lookup:
 * the costliest part of a branch on an 8086.
 */
static void pc_jump(long off)
{
    long o = (long)pc_off + off - 2;

    if ((unsigned long)o < PAGE_SIZE && (unsigned)o >= pc_bias)
        pc_off = (unsigned)o;
    else
        vm_set_pc(cur_pc() + off - 2);
}

static zbyte fetch_slow(void)
{
    if (pc_off < PAGE_SIZE) {           /* the cache replaced the page */
        vm_set_pc(cur_pc());
    } else {                            /* on into the next page */
        zaddr next = ((zaddr)pc_page + 1) << PAGE_SHIFT;
        if (pc_bias || next >= story_len)
            fatal_addr("read past the end of the story", cur_pc());
        vm_set_pc(next);
    }
    return pc_ptr[pc_off++];
}

#define FETCH() ((pc_off < PAGE_SIZE && pc_gen == cache_gen) \
                 ? pc_ptr[pc_off++] : fetch_slow())

static zword fetch_word(void)
{
    zword hi = FETCH();
    return (zword)(hi << 8 | FETCH());
}

zaddr unpack_routine(zword p)
{
    return version == 3 ? (zaddr)p << 1 : (zaddr)p << 2;
}

zaddr unpack_string(zword p)
{
    return version == 3 ? (zaddr)p << 1 : (zaddr)p << 2;
}

/* ---- variables --------------------------------------------------- */

static void push(zword v)
{
    if (sp >= STACK_WORDS)
        fatal("stack overflow");
    zstack[sp++] = v;
}

static zword pop(void)
{
    if (sp <= stack_floor)
        fatal("stack underflow");
    return zstack[--sp];
}

static zword *local_ptr(zbyte v)
{
    if (v > nlocals)
        fatal("reference to a local variable the routine does not have");
    return &locals[v - 1];
}

static zword var_read(zbyte v)
{
    if (v == 0)
        return pop();
    if (v < 16)
        return *local_ptr(v);
    return DW(globals + 2 * (v - 16));
}

static void var_write(zbyte v, zword x)
{
    if (v == 0)
        push(x);
    else if (v < 16)
        *local_ptr(v) = x;
    else {
        zword a = (zword)(globals + 2 * (v - 16));
        DB(a) = (zbyte)(x >> 8);
        DB(a + 1) = (zbyte)x;
    }
}

/* Indirect references (inc, load, store, pull ...): the stack top is
 * read or written in place (Standard 6.3.4). */
static zword var_peek(zbyte v)
{
    if (v == 0) {
        if (sp <= stack_floor)
            fatal("stack underflow");
        return zstack[sp - 1];
    }
    return var_read(v);
}

static void var_poke(zbyte v, zword x)
{
    if (v == 0) {
        if (sp <= stack_floor)
            fatal("stack underflow");
        zstack[sp - 1] = x;
    } else {
        var_write(v, x);
    }
}

static void store(zword x)
{
    var_write(FETCH(), x);
}

/* ---- branches, calls, returns ------------------------------------ */

static void do_return(zword v);

static void branch(int cond)
{
    zbyte b = FETCH();
    int off;

    if (b & 0x40) {
        off = b & 0x3F;
    } else {
        off = (b & 0x3F) << 8 | FETCH();
        if (off & 0x2000)
            off -= 0x4000;
    }
    if (((b & 0x80) != 0) != (cond != 0))
        return;
    if (off == 0 || off == 1)
        do_return((zword)off);
    else
        pc_jump(off);
}

static void set_frame(void)
{
    if (nframes == 0) {
        locals = 0;
        nlocals = 0;
        stack_floor = 0;
    } else {
        struct frame *f = &frames[nframes - 1];
        locals = &zstack[f->base];
        nlocals = f->nlocals;
        stack_floor = f->base + f->nlocals;
    }
}

/* Calls the routine at packed address op[0] with op[1..n-1]. */
static void call(int n, int flags, zbyte store_var)
{
    zaddr a;
    struct frame *f;
    unsigned i, nl;

    if (op[0] == 0) {           /* calling 0 returns false */
        if (!(flags & FR_DISCARD))
            var_write(store_var, 0);
        return;
    }
    a = unpack_routine(op[0]);
    if (a >= story_len)
        fatal_addr("call to an address past the end of the story", a);
    if (nframes >= MAX_FRAMES)
        fatal("too many nested calls");
    f = &frames[nframes];
    f->ret_pc = cur_pc();
    f->store = store_var;
    f->flags = (zbyte)flags;
    f->base = (zword)sp;
    f->args = (zbyte)((1u << (n - 1)) - 1);

    vm_set_pc(a);
    nl = FETCH();
    if (nl > 15)
        fatal_addr("routine has more than 15 locals", a);
    if (sp + nl > STACK_WORDS)
        fatal("stack overflow");
    f->nlocals = (zbyte)nl;
    for (i = 0; i < nl; i++) {
        zword v = version == 3 ? fetch_word() : 0;
        zstack[sp + i] = (i + 1 < (unsigned)n) ? op[i + 1] : v;
    }
    sp += nl;
    nframes++;
    set_frame();
}

static void do_return(zword v)
{
    struct frame *f;

    if (nframes == 0)
        fatal("return from the main routine");
    f = &frames[--nframes];
    sp = f->base;
    set_frame();
    vm_set_pc(f->ret_pc);
    if (f->flags & FR_INTERRUPT)
        interrupt_value = v;
    else if (!(f->flags & FR_DISCARD))
        var_write(f->store, v);
}

static void vm_loop(unsigned depth);

zword vm_call_interrupt(zword packed)
{
    unsigned depth = nframes;
    zaddr save_pc = cur_pc();

    op[0] = packed;
    interrupt_value = 0;
    call(1, FR_INTERRUPT, 0);
    if (packed != 0)
        vm_loop(depth);
    vm_set_pc(save_pc);
    return interrupt_value;
}

/* ---- random numbers ---------------------------------------------- */

zword rnd_seed_option;
int rnd_fixed;
static unsigned long rnd_state = 1;
static zword rnd_count, rnd_cycle;     /* predictable mode: 1..cycle */

static void rnd_seed(unsigned long s)
{
    rnd_state = s ? s : 0x2545F491UL;
}

static zword rnd_next(void)
{
    /* 32-bit xorshift; masked so a 64-bit host build agrees with DOS */
    rnd_state = (rnd_state ^ rnd_state << 13) & 0xFFFFFFFFUL;
    rnd_state ^= rnd_state >> 17;
    rnd_state = (rnd_state ^ rnd_state << 5) & 0xFFFFFFFFUL;
    return (zword)(rnd_state >> 9);
}

static zword do_random(zword n)
{
    if ((short)n > 0) {
        if (rnd_cycle) {
            rnd_count = (zword)(rnd_count % rnd_cycle + 1);
            return (zword)((rnd_count - 1) % n + 1);
        }
        return (zword)(rnd_next() % n + 1);
    }
    if (n == 0) {
        rnd_cycle = 0;
        if (!rnd_fixed)
            rnd_seed(os_ticks() * 69069UL + 1);
    } else if ((zword)-n < 1000) {  /* Standard 2.4: count 1..S */
        rnd_cycle = (zword)-n;
        rnd_count = 0;
    } else {
        rnd_cycle = 0;
        rnd_seed((zword)-n);
    }
    return 0;
}

/* ---- header ------------------------------------------------------ */

void vm_header(void)
{
    zbyte f1 = DB(H_FLAGS1);
    zword ext;

    if (version == 3) {
        f1 &= (zbyte)~0x70;     /* status line, split screen, pitch */
        f1 |= 0x20;             /* screen splitting is available */
    } else {
        f1 = 0x04 | 0x10 | 0x80;        /* bold, fixed-space, timed input */
        if (scr_colour_ok())
            f1 |= 0x01;
        DB(H_FLAGS2 + 1) &= (zbyte)~(0x08 | 0x20 | 0x80);
        if (undo_block == 0)
            DB(H_FLAGS2 + 1) &= (zbyte)~0x10;
        DB(H_SCREEN_W) = 0;
        DB(H_SCREEN_W + 1) = (zbyte)scr_cols();
        DB(H_SCREEN_H) = 0;
        DB(H_SCREEN_H + 1) = (zbyte)scr_rows();
        DB(H_FONT_W) = 1;
        DB(H_FONT_H) = 1;
        DB(H_DEF_BG) = 2;       /* black */
        DB(H_DEF_FG) = 9;       /* white */
    }
    DB(H_FLAGS1) = f1;
    DB(H_INTERP_NUM) = 6;       /* IBM PC */
    DB(H_INTERP_VER) = 'A';
    DB(H_SCREEN_ROWS) = (zbyte)scr_rows();
    DB(H_SCREEN_COLS) = (zbyte)scr_cols();
    DB(H_STD_REV) = 1;
    DB(H_STD_REV + 1) = 0;

    ext = DW(H_EXTENSION);
    if (version == 5 && ext != 0 && (unsigned long)ext + 2 <= dyn_size) {
        zword n = DW(ext), i;
        for (i = 1; i <= n && i <= 2; i++)     /* no mouse */
            if ((unsigned long)ext + 2 * i + 1 < dyn_size)
                ww((zword)(ext + 2 * i), 0);
    }
}

void vm_init(void)
{
    globals = DW(H_GLOBALS);
    vm_header();
    text_init();
    if (rnd_fixed)
        rnd_seed(rnd_seed_option);
    else
        rnd_seed(os_ticks() * 69069UL + 1);
    sp = 0;
    nframes = 0;
    set_frame();
    vm_set_pc(DW(H_START_PC));
}

void vm_restart(void)
{
    zbyte keep = DB(H_FLAGS2 + 1) & 0x03;       /* transcript, fixed */

    out_flush();
    if (mem_reload_dynamic() != 0)
        fatal("error reading the story file");
    DB(H_FLAGS2 + 1) = (zbyte)((DB(H_FLAGS2 + 1) & ~0x03) | keep);
    scr_split(0);
    scr_set_window(0);
    scr_erase_window(-1);
    undo_clear();
    vm_init();
}

zaddr vm_op_pc(void)
{
    return ((zaddr)op_page << PAGE_SHIFT) + op_off - page_bias(op_page);
}

/* ---- the opcodes ------------------------------------------------- */

static void illegal(void)
{
    fatal_addr("illegal opcode", vm_op_pc());
}

static void print_inline(void)
{
    zaddr a = text_print(cur_pc());
    vm_set_pc(a);
}

static zword do_save(void)
{
    zaddr resume = cur_pc();
    return (zword)save_game(resume);
}

/* Restore: on success the PC is that of the saved branch or store. */
static int do_restore(void)
{
    zaddr resume;

    if (!restore_game(&resume))
        return 0;
    set_frame();
    vm_set_pc(resume);
    return 1;
}

/*
 * Signed division and remainder on magnitudes, so that $8000 / -1 does
 * not raise the 8086's divide-overflow trap (INT 0), and C's truncation
 * toward zero holds whatever the compiler does with 16-bit idiv.
 */
static zword sdiv(zword a, zword b, int rem)
{
    zword ua = (a & 0x8000) ? (zword)-a : a;
    zword ub = (b & 0x8000) ? (zword)-b : b;

    if (b == 0)
        fatal("division by zero");
    if (rem) {
        zword r = (zword)(ua % ub);
        return (a & 0x8000) ? (zword)-r : r;
    } else {
        zword q = (zword)(ua / ub);
        return ((a ^ b) & 0x8000) ? (zword)-q : q;
    }
}

static void op_2(zbyte o)
{
    zword a = op[0], b = op[1];

    switch (o) {
    case 1: {                                   /* je */
        int i, eq = 0;
        if (nops < 2)
            fatal_addr("je needs two or more operands", vm_op_pc());
        for (i = 1; i < nops; i++)
            if (a == op[i])
                eq = 1;
        branch(eq);
        break;
    }
    case 2: branch((short)a < (short)b); break;          /* jl */
    case 3: branch((short)a > (short)b); break;          /* jg */
    case 4: {                                   /* dec_chk */
        zword v = (zword)(var_peek((zbyte)a) - 1);
        var_poke((zbyte)a, v);
        branch((short)v < (short)b);
        break;
    }
    case 5: {                                   /* inc_chk */
        zword v = (zword)(var_peek((zbyte)a) + 1);
        var_poke((zbyte)a, v);
        branch((short)v > (short)b);
        break;
    }
    case 6: branch(obj_parent(a) == b); break;           /* jin */
    case 7: branch((a & b) == b); break;                 /* test */
    case 8: store(a | b); break;                         /* or */
    case 9: store(a & b); break;                         /* and */
    case 10: branch(obj_attr(a, b)); break;              /* test_attr */
    case 11: obj_set_attr(a, b, 1); break;               /* set_attr */
    case 12: obj_set_attr(a, b, 0); break;               /* clear_attr */
    case 13: var_poke((zbyte)a, b); break;               /* store */
    case 14: obj_insert(a, b); break;                    /* insert_obj */
    case 15: store(rw((zword)(a + 2 * b))); break;       /* loadw */
    case 16: store(RB((zword)(a + b))); break;           /* loadb */
    case 17: store(prop_get(a, b)); break;               /* get_prop */
    case 18: store(prop_addr(a, b)); break;              /* get_prop_addr */
    case 19: store(prop_next(a, b)); break;              /* get_next_prop */
    case 20: store((zword)(a + b)); break;               /* add */
    case 21: store((zword)(a - b)); break;               /* sub */
    case 22: store((zword)((short)a * (short)b)); break; /* mul */
    case 23: store(sdiv(a, b, 0)); break;                /* div */
    case 24: store(sdiv(a, b, 1)); break;                /* mod */
    case 25:                                             /* call_2s */
        if (version < 4) illegal();
        call(nops, 0, FETCH());
        break;
    case 26:                                             /* call_2n */
        if (version < 5) illegal();
        call(nops, FR_DISCARD, 0);
        break;
    case 27:                                             /* set_colour */
        if (version < 5) illegal();
        scr_colour((short)a, (short)b);
        break;
    case 28:                                             /* throw */
        if (version < 5) illegal();
        if (b == 0 || b > nframes)
            fatal_addr("throw to a frame that does not exist", vm_op_pc());
        nframes = b;
        set_frame();
        do_return(a);
        break;
    default:
        illegal();
    }
}

static void op_1(zbyte o)
{
    zword a = op[0];

    switch (o) {
    case 0: branch(a == 0); break;                       /* jz */
    case 1: {                                            /* get_sibling */
        zword s = obj_sibling(a);
        store(s);
        branch(s != 0);
        break;
    }
    case 2: {                                            /* get_child */
        zword c = obj_child(a);
        store(c);
        branch(c != 0);
        break;
    }
    case 3: store(obj_parent(a)); break;                 /* get_parent */
    case 4: store(prop_len(a)); break;                   /* get_prop_len */
    case 5: var_poke((zbyte)a, (zword)(var_peek((zbyte)a) + 1)); break;
    case 6: var_poke((zbyte)a, (zword)(var_peek((zbyte)a) - 1)); break;
    case 7: text_print(a); break;                        /* print_addr */
    case 8:                                              /* call_1s */
        if (version < 4) illegal();
        call(1, 0, FETCH());
        break;
    case 9: obj_remove(a); break;                        /* remove_obj */
    case 10: text_print(obj_name(a)); break;             /* print_obj */
    case 11: do_return(a); break;                        /* ret */
    case 12: pc_jump((short)a); break;                   /* jump */
    case 13: text_print(unpack_string(a)); break;        /* print_paddr */
    case 14: store(var_peek((zbyte)a)); break;           /* load */
    case 15:
        if (version < 5)
            store((zword)~a);                            /* not */
        else
            call(1, FR_DISCARD, 0);                      /* call_1n */
        break;
    }
}

static void op_0(zbyte o)
{
    switch (o) {
    case 0: do_return(1); break;                         /* rtrue */
    case 1: do_return(0); break;                         /* rfalse */
    case 2: print_inline(); break;                       /* print */
    case 3:                                              /* print_ret */
        print_inline();
        out_char(13);
        do_return(1);
        break;
    case 4: break;                                       /* nop */
    case 5:                                              /* save */
        if (version >= 5) illegal();
        branch(do_save());
        break;
    case 6:                                              /* restore */
        if (version >= 5) illegal();
        if (do_restore())
            branch(1);
        else
            branch(0);
        break;
    case 7: vm_restart(); break;                         /* restart */
    case 8: do_return(pop()); break;                     /* ret_popped */
    case 9:
        if (version < 5)
            pop();                                       /* pop */
        else
            store((zword)nframes);                       /* catch */
        break;
    case 10: vm_quit = 1; break;                         /* quit */
    case 11: out_char(13); break;                        /* new_line */
    case 12:                                             /* show_status */
        if (version == 3)
            io_status_line();
        break;
    case 13:                                             /* verify */
        branch(mem_checksum() == DW(H_CHECKSUM));
        break;
    case 15:                                             /* piracy */
        if (version < 5) illegal();
        branch(1);
        break;
    default:
        illegal();
    }
}

/* Table opcodes, kept out of op_var so that its register allocation
 * (and so every VAR opcode) is not burdened by their range checks. */

static void op_get_cursor(void)
{
    zword a = op[0];
    int r, col;

    out_flush();
    scr_get_cursor(&r, &col);
    mem_need_dyn(a, 4, "get_cursor array outside dynamic memory");
    ww(a, (zword)r);
    ww((zword)(a + 2), (zword)col);
}

static void op_scan_table(void)
{
    zword a = op[0], b = op[1], c = op[2];
    zword form = nops > 3 ? op[3] : 0x82, len = form & 0x7F, i;
    zaddr addr = b;         /* 32-bit: no wrap past $FFFF */
    zword found = 0;

    if (len == 0)
        len = 1;            /* would never advance */
    for (i = 0; i < c; i++) {
        zword v;
        mem_need_bytes(addr, (form & 0x80) ? 2 : 1,
                       "scan_table past the end of memory");
        v = (form & 0x80) ? rw(addr) : RB(addr);
        if (v == a) {
            found = (zword)addr;
            break;
        }
        addr += len;
    }
    store(found);
    branch(found != 0);
}

static void op_encode_text(void)
{
    zword a = op[0], b = op[1], c = op[2];
    zbyte zs[10], out[6];
    int i;

    for (i = 0; i < 9 && i < (int)b; i++) {
        zaddr at = (zaddr)a + c + i;
        mem_need_bytes(at, 1, "encode_text past the end of memory");
        zs[i] = RB(at);
    }
    text_encode(zs, i, out);
    mem_need_dyn(op[3], 6, "encode_text buffer outside dynamic memory");
    for (i = 0; i < 6; i++)
        DB((zaddr)op[3] + i) = out[i];
}

static void op_copy_table(void)
{
    zword a = op[0], b = op[1], c = op[2];
    short size = (short)c;
    zaddr n = size < 0 ? (zaddr)(-(long)size) : (zaddr)size, i;

    if (b == 0) {           /* zero the first table */
        mem_need_dyn(a, n, "copy_table outside dynamic memory");
        for (i = 0; i < n; i++)
            DB((zaddr)a + i) = 0;
        return;
    }
    mem_need_bytes(a, n, "copy_table past the end of memory");
    mem_need_dyn(b, n, "copy_table outside dynamic memory");
    if (size < 0 || b < a || b >= (zaddr)a + n) {
        for (i = 0; i < n; i++)        /* forwards */
            DB((zaddr)b + i) = RB((zaddr)a + i);
    } else {
        for (i = n; i-- > 0; )         /* backwards: overlapping */
            DB((zaddr)b + i) = RB((zaddr)a + i);
    }
}

static void op_print_table(void)
{
    zword a = op[0], b = op[1], c = op[2];
    zword h = nops > 2 ? c : 1, skip = nops > 3 ? op[3] : 0, r, i;
    int row, col;

    out_flush();
    scr_get_cursor(&row, &col);
    for (r = 0; r < h; r++) {
        if (r > 0) {
            out_flush();
            if (scr_window() == 1)
                scr_set_cursor(row + r, col);
            else
                out_char(13);
        }
        mem_need_bytes(a, b, "print_table past the end of memory");
        for (i = 0; i < b; i++, a++)
            out_char(RB(a));
        if ((zaddr)a + skip > 0xFFFFUL && r + 1 < h)
            fatal_addr("print_table past the end of memory", a);
        a = (zword)(a + skip);
    }
}

static void op_var(zbyte o)
{
    zword a = op[0], b = op[1], c = op[2];

    switch (o) {
    case 0: call(nops, 0, FETCH()); break;               /* call_vs */
    case 1: ww((zword)(a + 2 * b), c); break;            /* storew */
    case 2: wb((zword)(a + b), (zbyte)c); break;         /* storeb */
    case 3: prop_put(a, b, c); break;                    /* put_prop */
    case 4: {                                            /* sread/aread */
        zword t;
        if (version == 3)
            io_status_line();
        t = io_read(a, nops > 1 ? b : 0, nops > 2 ? c : 0,
                    nops > 3 ? op[3] : 0);
        if (version >= 5)
            store(t);
        break;
    }
    case 5: out_char(a); break;                          /* print_char */
    case 6: out_num((short)a); break;                    /* print_num */
    case 7: store(do_random(a)); break;                  /* random */
    case 8: push(a); break;                              /* push */
    case 9: var_poke((zbyte)a, pop()); break;            /* pull */
    case 10: out_flush(); scr_split((short)a); break;    /* split_window */
    case 11: out_flush(); scr_set_window(a); break;      /* set_window */
    case 12:                                             /* call_vs2 */
        if (version < 4) illegal();
        call(nops, 0, FETCH());
        break;
    case 13:                                             /* erase_window */
        if (version < 4) illegal();
        out_flush();
        scr_erase_window((short)a);
        break;
    case 14:                                             /* erase_line */
        if (version < 4) illegal();
        out_flush();
        if (a == 1)
            scr_erase_line();
        break;
    case 15:                                             /* set_cursor */
        if (version < 4) illegal();
        out_flush();
        scr_set_cursor((short)a, (short)b);
        break;
    case 16: if (version < 4) illegal(); op_get_cursor(); break;
    case 17:                                             /* set_text_style */
        if (version < 4) illegal();
        out_flush();
        scr_style(a);
        break;
    case 18:                                             /* buffer_mode */
        if (version < 4) illegal();
        out_flush();
        scr_buffer_mode(a);
        break;
    case 19: out_stream((short)a, b); break;             /* output_stream */
    case 20: in_stream((short)a); break;                 /* input_stream */
    case 21:                                             /* sound_effect */
        if (nops == 0 || a == 1 || a == 2)
            io_beep();
        break;
    case 22:                                             /* read_char */
        if (version < 4) illegal();
        store(io_read_char(nops > 1 ? b : 0, nops > 2 ? c : 0));
        break;
    case 23: if (version < 4) illegal(); op_scan_table(); break;
    case 24:                                             /* not */
        if (version < 5) illegal();
        store((zword)~a);
        break;
    case 25:                                             /* call_vn */
    case 26:                                             /* call_vn2 */
        if (version < 5) illegal();
        call(nops, FR_DISCARD, 0);
        break;
    case 27:                                             /* tokenise */
        if (version < 5) illegal();
        text_tokenise(a, b, nops > 2 ? c : 0, nops > 3 ? op[3] != 0 : 0);
        break;
    case 28: if (version < 5) illegal(); op_encode_text(); break;
    case 29: if (version < 5) illegal(); op_copy_table(); break;
    case 30: if (version < 5) illegal(); op_print_table(); break;
    case 31:                                             /* check_arg_count */
        if (version < 5) illegal();
        branch(nframes > 0 && a >= 1 && a <= 7 &&
               (frames[nframes - 1].args & (1 << (a - 1))) != 0);
        break;
    default:
        illegal();
    }
}

static void op_ext(zbyte o)
{
    zword a = op[0], b = op[1];

    switch (o) {
    case 0:                                              /* save */
        if (nops >= 2)
            store((zword)save_aux(a, b, nops > 2 ? op[2] : 0));
        else
            store(do_save());
        break;
    case 1:                                              /* restore */
        if (nops >= 2)
            store((zword)restore_aux(a, b, nops > 2 ? op[2] : 0));
        else if (do_restore())
            store(2);
        else
            store(0);
        break;
    case 2:                                              /* log_shift */
        if ((short)b >= 16 || (short)b <= -16)
            store(0);
        else if ((short)b >= 0)
            store((zword)(a << b));
        else
            store((zword)(a >> -(short)b));
        break;
    case 3:                                              /* art_shift */
        if ((short)b >= 16)
            store(0);
        else if ((short)b >= 0)
            store((zword)(a << b));
        else {
            short s = (short)a;
            int n = -(short)b;
            store((zword)(n >= 16 ? (s < 0 ? -1 : 0) : s >> n));
        }
        break;
    case 4: {                                            /* set_font */
        static zword font = 1;
        zword prev = font;
        if (a == 0)
            store(font);
        else if (a == 1 || a == 4) {
            font = a;
            store(prev);
        } else {
            store(0);
        }
        break;
    }
    case 9: {                                            /* save_undo */
        zaddr resume = cur_pc();
        store((zword)(undo_block ? save_undo(resume) : (zword)-1));
        break;
    }
    case 10: {                                           /* restore_undo */
        zaddr resume;
        if (undo_block && restore_undo(&resume)) {
            set_frame();
            vm_set_pc(resume);
            store(2);
        } else {
            store(0);
        }
        break;
    }
    case 11:                                             /* print_unicode */
        out_char(text_from_unicode(a) ? text_from_unicode(a) : '?');
        break;
    case 12:                                             /* check_unicode */
        store((zword)(text_from_unicode(a) ? 3 : 0));
        break;
    default:
        /* Standard 1.0, 14.2: ignore unknown extended opcodes. */
        break;
    }
}

/* Reads the operand types byte TYPES into op[]. Stops at "omitted". */
static void operands(zbyte types)
{
    int i;

    for (i = 6; i >= 0; i -= 2) {
        switch ((types >> i) & 3) {
        case 0: op[nops++] = fetch_word(); break;
        case 1: op[nops++] = FETCH(); break;
        case 2: op[nops++] = var_read(FETCH()); break;
        case 3: return;
        }
    }
}

static void step(void)
{
    zbyte o;

    op_page = pc_page;          /* not cur_pc(): 32-bit work on an 8086 */
    op_off = pc_off;
    o = FETCH();
    nops = 0;
    if (o < 0x80) {                             /* long: 2OP */
        op[0] = (o & 0x40) ? var_read(FETCH()) : FETCH();
        op[1] = (o & 0x20) ? var_read(FETCH()) : FETCH();
        nops = 2;
        op_2(o & 0x1F);
    } else if (o < 0xC0) {                      /* short */
        int type = (o >> 4) & 3;
        if (type == 3) {
            if (o == 0xBE && version >= 5) {    /* extended */
                zbyte e = FETCH();
                operands(FETCH());
                op_ext(e);
            } else {
                op_0(o & 0x0F);
            }
        } else {
            op[0] = type == 0 ? fetch_word()
                  : type == 1 ? FETCH() : var_read(FETCH());
            nops = 1;
            op_1(o & 0x0F);
        }
    } else {                                    /* variable */
        zbyte t = FETCH();
        if (o == 0xEC || o == 0xFA) {           /* call_vs2, call_vn2 */
            zbyte t2 = FETCH();
            operands(t);
            if (nops == 4)
                operands(t2);
        } else {
            operands(t);
        }
        if (o < 0xE0)
            op_2(o & 0x1F);
        else
            op_var(o & 0x1F);
    }
}

static void vm_loop(unsigned depth)
{
    while (!vm_quit && nframes > depth)
        step();
}

void vm_run(void)
{
    while (!vm_quit)
        step();
}
