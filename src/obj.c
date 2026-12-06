/*
 * obj.c - the object tree, attributes and properties (Standard 12)
 *
 * V3: 255 objects of 9 bytes, 32 attributes, 31 default properties.
 * V5: 65535 objects of 14 bytes, 48 attributes, 63 default properties.
 * The tree must be in dynamic memory; every entry address is checked.
 * Object 0 means "nothing": reading its relatives gives 0 and changing
 * it does nothing, as most interpreters allow, since some games do.
 */

#include "zm.h"

#define V3 (version == 3)

static zword obj_addr(zword o)
{
    zword tab = DW(H_OBJECTS);
    unsigned long a;

    if (V3) {
        if (o > 255)
            fatal("object number out of range");
        a = (unsigned long)tab + 62 + 9UL * (o - 1);
    } else {
        a = (unsigned long)tab + 126 + 14UL * (o - 1);
    }
    if (a + (V3 ? 9 : 14) > dyn_size)
        fatal("object number out of range");
    return (zword)a;
}

static zword rel(zword o, int which)    /* 0 parent, 1 sibling, 2 child */
{
    zword a;

    if (o == 0)
        return 0;
    a = obj_addr(o);
    return V3 ? DB(a + 4 + which) : DW(a + 6 + 2 * which);
}

static void set_rel(zword o, int which, zword v)
{
    zword a = obj_addr(o);

    if (V3)
        DB(a + 4 + which) = (zbyte)v;
    else {
        DB(a + 6 + 2 * which) = (zbyte)(v >> 8);
        DB(a + 7 + 2 * which) = (zbyte)v;
    }
}

zword obj_parent(zword o)  { return rel(o, 0); }
zword obj_sibling(zword o) { return rel(o, 1); }
zword obj_child(zword o)   { return rel(o, 2); }

int obj_attr(zword o, zword n)
{
    if (o == 0 || n >= (V3 ? 32 : 48))
        return 0;
    return (DB(obj_addr(o) + (n >> 3)) & (0x80 >> (n & 7))) != 0;
}

void obj_set_attr(zword o, zword n, int on)
{
    zword a;

    if (o == 0 || n >= (V3 ? 32 : 48))
        return;
    a = (zword)(obj_addr(o) + (n >> 3));
    if (on)
        DB(a) |= (zbyte)(0x80 >> (n & 7));
    else
        DB(a) &= (zbyte)~(0x80 >> (n & 7));
}

void obj_remove(zword o)
{
    zword p, c;

    if (o == 0)
        return;
    p = obj_parent(o);
    if (p == 0)
        return;
    c = obj_child(p);
    if (c == o) {
        set_rel(p, 2, obj_sibling(o));
    } else {
        unsigned guard = 0;
        while (c != 0) {
            zword s = obj_sibling(c);
            if (s == o) {
                set_rel(c, 1, obj_sibling(o));
                break;
            }
            c = s;
            if (++guard == 0)
                fatal("object tree is circular");
        }
    }
    set_rel(o, 0, 0);
    set_rel(o, 1, 0);
}

void obj_insert(zword o, zword d)
{
    if (o == 0 || d == 0)
        return;
    obj_remove(o);
    set_rel(o, 0, d);
    set_rel(o, 1, obj_child(d));
    set_rel(d, 2, o);
}

static zword prop_table(zword o)
{
    return DW(obj_addr(o) + (V3 ? 7 : 12));
}

zword obj_name(zword o)
{
    if (o == 0)
        fatal("print_obj of object 0");
    return (zword)(prop_table(o) + 1);
}

/* The first property's size byte. */
static zword first_prop(zword o)
{
    zword t = prop_table(o);
    zaddr a = (zaddr)t + 1 + 2 * RB(t);

    if (a > 0xFFFFUL)
        fatal("property table is corrupt");
    return (zword)a;
}

/* Number and data length of the property whose size byte is at *A;
 * moves *A to its data. */
static zword prop_head(zword *a, zword *len)
{
    zbyte b = RB(*a);

    if (V3) {
        *len = (zword)((b >> 5) + 1);
        (*a)++;
        return b & 0x1F;
    }
    if (b & 0x80) {
        *len = RB(*a + 1) & 0x3F;
        if (*len == 0)
            *len = 64;
        *a += 2;
    } else {
        *len = (b & 0x40) ? 2 : 1;
        (*a)++;
    }
    return b & 0x3F;
}

/* The data address of property P of O and its length, or 0. */
static zword find_prop(zword o, zword p, zword *len)
{
    zword a = first_prop(o);
    unsigned guard = 0;

    for (;;) {
        zword d = a, n = prop_head(&d, len);
        if (n == 0 || n < p)        /* properties are in descending order */
            return 0;
        if (n == p)
            return d;
        if ((zaddr)d + *len > 0xFFFFUL || ++guard > 64)
            fatal("property list is corrupt");
        a = (zword)(d + *len);
    }
}

zword prop_get(zword o, zword p)
{
    zword len, a;

    if (o == 0)
        return 0;
    if (p == 0 || p > (V3 ? 31 : 63))
        fatal("get_prop: property number out of range");
    a = find_prop(o, p, &len);
    if (a == 0)
        return rw((zword)(DW(H_OBJECTS) + 2 * (p - 1)));
    return len == 1 ? RB(a) : rw(a);
}

void prop_put(zword o, zword p, zword v)
{
    zword len, a;

    if (o == 0)
        return;
    a = find_prop(o, p, &len);
    if (a == 0)
        fatal("put_prop: the object does not have the property");
    if (len == 1)
        wb(a, (zbyte)v);
    else
        ww(a, v);
}

zword prop_addr(zword o, zword p)
{
    zword len;

    if (o == 0)
        return 0;
    return find_prop(o, p, &len);
}

zword prop_len(zword a)
{
    zbyte b;

    if (a == 0)
        return 0;
    b = RB((zword)(a - 1));
    if (V3)
        return (zword)((b >> 5) + 1);
    if (b & 0x80) {
        b &= 0x3F;
        return b ? b : 64;
    }
    return (b & 0x40) ? 2 : 1;
}

zword prop_next(zword o, zword p)
{
    zword a, len, n;

    if (o == 0)
        return 0;
    if (p == 0) {
        a = first_prop(o);
        return prop_head(&a, &len);
    }
    a = find_prop(o, p, &len);
    if (a == 0)
        fatal("get_next_prop: the object does not have the property");
    a = (zword)(a + len);
    n = prop_head(&a, &len);
    return n;
}
