/*
 * text.c - Z-strings, ZSCII, dictionary encoding and tokenisation
 *
 * Standard 3 (text), 13 (dictionary and lexical analysis).  Characters
 * reach the screen as code page 437, the IBM PC's character set; see
 * README, "Characters", for the mapping.
 */

#include "zm.h"

static const char a2_default[] = " \r0123456789.,!?_#'\"/\\-:()";
static zbyte alphabet[78];      /* A0, A1, A2: ZSCII for Z-characters 6..31 */
static zword abbrevs;
static zword unicode_table;     /* V5 header extension word 3, or 0 */

/* Standard 3.8.5.3: the default Unicode of ZSCII 155..223. */
static const zword default_unicode[69] = {
    0xE4, 0xF6, 0xFC, 0xC4, 0xD6, 0xDC, 0xDF, 0xBB, 0xAB, 0xEB, 0xEF, 0xFF,
    0xCB, 0xCF, 0xE1, 0xE9, 0xED, 0xF3, 0xFA, 0xFD, 0xC1, 0xC9, 0xCD, 0xD3,
    0xDA, 0xDD, 0xE0, 0xE8, 0xEC, 0xF2, 0xF9, 0xC0, 0xC8, 0xCC, 0xD2, 0xD9,
    0xE2, 0xEA, 0xEE, 0xF4, 0xFB, 0xC2, 0xCA, 0xCE, 0xD4, 0xDB, 0xE5, 0xC5,
    0xF8, 0xD8, 0xE3, 0xF1, 0xF5, 0xC3, 0xD1, 0xD5, 0xE6, 0xC6, 0xE7, 0xC7,
    0xFE, 0xF0, 0xDE, 0xD0, 0xA3, 0x153, 0x152, 0xA1, 0xBF
};

/* Latin-1 U+00A0..U+00FF in code page 437, or the nearest ASCII. */
static const zbyte latin1_cp437[96] = {
    0x20, 0xAD, 0x9B, 0x9C, 0x3F, 0x9D, 0x3F, 0x3F, 0x3F, 0x3F, 0xA6, 0xAE,
    0xAA, 0x3F, 0x3F, 0x3F, 0xF8, 0xF1, 0xFD, 0x3F, 0x3F, 0xE6, 0x3F, 0xFA,
    0x3F, 0x3F, 0xA7, 0xAF, 0xAC, 0xAB, 0x3F, 0xA8, 0x41, 0x41, 0x41, 0x41,
    0x8E, 0x8F, 0x92, 0x80, 0x45, 0x90, 0x45, 0x45, 0x49, 0x49, 0x49, 0x49,
    0x44, 0xA5, 0x4F, 0x4F, 0x4F, 0x4F, 0x99, 0x78, 0xED, 0x55, 0x55, 0x55,
    0x9A, 0x59, 0x50, 0xE1, 0x85, 0xA0, 0x83, 0x61, 0x84, 0x86, 0x91, 0x87,
    0x8A, 0x82, 0x88, 0x89, 0x8D, 0xA1, 0x8C, 0x8B, 0x64, 0xA4, 0x95, 0xA2,
    0x93, 0x6F, 0x94, 0xF6, 0xED, 0x97, 0xA3, 0x96, 0x81, 0x79, 0x70, 0x98
};

void text_init(void)
{
    zword a = version >= 5 ? DW(H_ALPHABET) : 0;
    int i;

    for (i = 0; i < 26; i++) {
        alphabet[i] = (zbyte)('a' + i);
        alphabet[26 + i] = (zbyte)('A' + i);
        alphabet[52 + i] = (zbyte)a2_default[i];
    }
    if (a != 0) {
        for (i = 0; i < 78; i++)
            alphabet[i] = RB((zword)(a + i));
        alphabet[52] = ' ';     /* escape, never printed */
        alphabet[53] = '\r';    /* A2 Z-character 7 is always newline */
    }
    abbrevs = DW(H_ABBREVS);
    unicode_table = 0;
    if (version >= 5) {
        zword ext = DW(H_EXTENSION);
        if (ext != 0 && rw(ext) >= 3)
            unicode_table = rw((zword)(ext + 6));
    }
}

zword text_unicode(zword z)
{
    if (z >= 32 && z <= 126)
        return z;
    if (z >= 155 && z <= 251) {
        if (unicode_table) {
            if (z - 155 < RB(unicode_table))
                return rw((zword)(unicode_table + 1 + 2 * (z - 155)));
        } else if (z <= 223) {
            return default_unicode[z - 155];
        }
    }
    return '?';
}

zword text_from_unicode(zword u)
{
    zword z;

    if (u >= 32 && u <= 126)
        return u;
    for (z = 155; z <= 251; z++)
        if (text_unicode(z) == u)
            return z;
    return 0;
}

/* The code page 437 byte for printable ZSCII Z. */
zbyte text_cp437(zword z)
{
    zword u;

    if (z >= 32 && z <= 126)
        return (zbyte)z;
    u = text_unicode(z);
    if (u >= 0xA0 && u <= 0xFF)
        return latin1_cp437[u - 0xA0];
    if (u == 0x152 || u == 0x153)       /* OE, oe */
        return u == 0x152 ? 'O' : 'o';
    if (u >= 32 && u <= 126)
        return (zbyte)u;
    return '?';
}

/* The ZSCII for code page 437 byte C typed at the keyboard, or 0. */
zword text_from_cp437(zbyte c)
{
    zword z;

    if (c >= 32 && c <= 126)
        return c;
    if (c < 0x80)
        return 0;
    for (z = 155; z <= 251; z++)
        if (text_cp437(z) == c && text_unicode(z) >= 0xA0)
            return z;
    return 0;
}

/* ---- decoding ---------------------------------------------------- */

static zaddr decode(zaddr a, int in_abbrev)
{
    int shift = 0, esc = 0, abbrev = 0;
    zword zc10 = 0;
    zword w;

    do {
        int i;
        w = rw(a);
        a += 2;
        for (i = 10; i >= 0; i -= 5) {
            int c = (w >> i) & 0x1F;
            if (esc == 2) {             /* high 5 bits of 10-bit ZSCII */
                zc10 = (zword)(c << 5);
                esc = 1;
            } else if (esc == 1) {
                out_char(zc10 | c);
                esc = 0;
            } else if (abbrev) {
                zword e = (zword)(32 * (abbrev - 1) + c);
                abbrev = 0;
                decode((zaddr)rw((zword)(abbrevs + 2 * e)) * 2, 1);
            } else if (c == 0) {
                out_char(' ');
                shift = 0;
            } else if (c <= 3) {
                if (in_abbrev)
                    fatal("abbreviation within an abbreviation");
                abbrev = c;
                shift = 0;
            } else if (c <= 5) {
                shift = c - 3;
            } else {
                if (shift == 2 && c == 6)
                    esc = 2;
                else
                    out_char(alphabet[shift * 26 + c - 6]);
                shift = 0;
            }
        }
    } while (!(w & 0x8000));
    return a;
}

zaddr text_print(zaddr a)
{
    return decode(a, 0);
}

/* ---- encoding ---------------------------------------------------- */

void text_encode(const zbyte *zs, int n, zbyte *out)
{
    int res = version == 3 ? 6 : 9;
    zbyte zc[12];
    int k = 0, i, j;

    for (i = 0; i < n && k < res; i++) {
        zbyte c = zs[i];
        for (j = 0; j < 78; j++)
            if (alphabet[j] == c && j != 52 && j != 53)
                break;
        if (j < 26) {
            zc[k++] = (zbyte)(j + 6);
        } else if (j < 78) {
            zc[k++] = (zbyte)(j < 52 ? 4 : 5);
            zc[k++] = (zbyte)(j % 26 + 6);
        } else {
            zc[k++] = 5;
            zc[k++] = 6;
            zc[k++] = (zbyte)(c >> 5);
            zc[k++] = (zbyte)(c & 0x1F);
        }
    }
    while (k < res)
        zc[k++] = 5;
    for (i = 0; i < res / 3; i++) {
        zword w = (zword)(zc[3 * i] << 10 | zc[3 * i + 1] << 5 | zc[3 * i + 2]);
        if (i == res / 3 - 1)
            w |= 0x8000;
        out[2 * i] = (zbyte)(w >> 8);
        out[2 * i + 1] = (zbyte)w;
    }
}

/* ---- tokenisation ------------------------------------------------ */

static zword lookup(zword dict, const zbyte *word, int n)
{
    zbyte key[6];
    int klen = version == 3 ? 4 : 6;
    zword nsep = RB(dict), elen, e0;
    short count;
    int i;

    text_encode(word, n, key);
    elen = RB((zword)(dict + 1 + nsep));
    count = (short)rw((zword)(dict + 2 + nsep));
    e0 = (zword)(dict + 4 + nsep);
    if (elen < klen)
        return 0;
    if (count > 0) {                    /* sorted: binary search */
        int lo = 0, hi = count - 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            zword e = (zword)(e0 + (zword)mid * elen);
            int cmp = 0;
            for (i = 0; i < klen && cmp == 0; i++)
                cmp = (int)key[i] - (int)RB((zword)(e + i));
            if (cmp == 0)
                return e;
            if (cmp < 0)
                hi = mid - 1;
            else
                lo = mid + 1;
        }
    } else {                            /* user dictionary, unsorted */
        int m;
        for (m = 0; m < -count; m++) {
            zword e = (zword)(e0 + (zword)m * elen);
            for (i = 0; i < klen; i++)
                if (key[i] != RB((zword)(e + i)))
                    break;
            if (i == klen)
                return e;
        }
    }
    return 0;
}

void text_tokenise(zword text, zword parse, zword dict, int skip)
{
    zbyte word[64];
    zaddr start, end, p;        /* 32-bit: no wrap past $FFFF */
    zword nsep, max, count = 0;
    int i, n;

    if (dict == 0)
        dict = DW(H_DICTIONARY);
    nsep = RB(dict);
    if (version == 3) {
        start = (zaddr)text + 1;
        for (end = start; end < 0x10000UL && RB(end) != 0; end++)
            if (end - start > 255)
                break;
    } else {
        start = (zaddr)text + 2;
        end = start + RB((zaddr)text + 1);
    }
    mem_need_bytes(start, end - start, "text buffer past the end of memory");
    mem_need_dyn(parse, 2, "parse buffer outside dynamic memory");
    max = DB(parse);
    p = start;
    while (p < end && count < max) {
        zbyte c = RB(p);
        zaddr wstart = p;
        int sep = 0;
        if (c == ' ') {
            p++;
            continue;
        }
        for (i = 0; i < nsep; i++)
            if (RB((zword)(dict + 1 + i)) == c)
                sep = 1;
        if (sep) {
            p++;
        } else {
            while (p < end) {
                c = RB(p);
                if (c == ' ')
                    break;
                for (i = 0; i < nsep; i++)
                    if (RB((zword)(dict + 1 + i)) == c)
                        break;
                if (i < nsep)
                    break;
                p++;
            }
        }
        n = (int)(p - wstart);
        for (i = 0; i < n && i < (int)sizeof word; i++)
            word[i] = RB(wstart + i);
        {
            zword e = lookup(dict, word, i);
            zaddr slot = (zaddr)parse + 2 + 4UL * count;
            if (!(skip && e == 0)) {
                mem_need_dyn(slot, 4, "parse buffer overflows dynamic memory");
                DB(slot) = (zbyte)(e >> 8);
                DB(slot + 1) = (zbyte)e;
                DB(slot + 2) = (zbyte)n;
                DB(slot + 3) = (zbyte)(wstart - text);
            }
        }
        count++;
    }
    DB((zaddr)parse + 1) = (zbyte)count;
}
