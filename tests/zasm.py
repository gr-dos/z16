#!/usr/bin/env python3
"""zasm.py - a small Z-code assembler for z16's diagnostic stories.

Independently written for z16's tests (MIT, like the rest of z16).  It
builds V3 and V5 story files from Python: a header, an object table,
globals, a dictionary, routines and strings.  Only what the tests need:
operands are ints (constants), 'sp' (the stack), ('l', n) locals,
('g', n) globals (n = 0 for variable 16), Label objects and
Routine/String references (packed addresses).

    s = Story(5)
    main = s.routine('main', nlocals=0)
    main.op('print', text='Hello.')
    main.op('new_line')
    main.op('quit')
    s.main = main
    open('hello.z5', 'wb').write(s.build())
"""

# name: (kind, number, store, branch)
OPS = {}
for n, (name, st, br) in enumerate([
        (None, 0, 0), ('je', 0, 1), ('jl', 0, 1), ('jg', 0, 1),
        ('dec_chk', 0, 1), ('inc_chk', 0, 1), ('jin', 0, 1), ('test', 0, 1),
        ('or', 1, 0), ('and', 1, 0), ('test_attr', 0, 1), ('set_attr', 0, 0),
        ('clear_attr', 0, 0), ('store', 0, 0), ('insert_obj', 0, 0),
        ('loadw', 1, 0), ('loadb', 1, 0), ('get_prop', 1, 0),
        ('get_prop_addr', 1, 0), ('get_next_prop', 1, 0), ('add', 1, 0),
        ('sub', 1, 0), ('mul', 1, 0), ('div', 1, 0), ('mod', 1, 0),
        ('call_2s', 1, 0), ('call_2n', 0, 0), ('set_colour', 0, 0),
        ('throw', 0, 0)]):
    if name:
        OPS[name] = ('2OP', n, st, br)
for n, (name, st, br) in enumerate([
        ('jz', 0, 1), ('get_sibling', 1, 1), ('get_child', 1, 1),
        ('get_parent', 1, 0), ('get_prop_len', 1, 0), ('inc', 0, 0),
        ('dec', 0, 0), ('print_addr', 0, 0), ('call_1s', 1, 0),
        ('remove_obj', 0, 0), ('print_obj', 0, 0), ('ret', 0, 0),
        ('jump', 0, 0), ('print_paddr', 0, 0), ('load', 1, 0),
        ('call_1n', 0, 0)]):
    OPS[name] = ('1OP', n, st, br)
OPS['not_v3'] = ('1OP', 15, 1, 0)
for n, (name, st, br) in enumerate([
        ('rtrue', 0, 0), ('rfalse', 0, 0), ('print', 0, 0),
        ('print_ret', 0, 0), ('nop', 0, 0), ('save_v3', 0, 1),
        ('restore_v3', 0, 1), ('restart', 0, 0), ('ret_popped', 0, 0),
        ('pop', 0, 0), ('quit', 0, 0), ('new_line', 0, 0),
        ('show_status', 0, 0), ('verify', 0, 1), (None, 0, 0),
        ('piracy', 0, 1)]):
    if name:
        OPS[name] = ('0OP', n, st, br)
OPS['catch'] = ('0OP', 9, 1, 0)
for n, (name, st, br) in enumerate([
        ('call_vs', 1, 0), ('storew', 0, 0), ('storeb', 0, 0),
        ('put_prop', 0, 0), ('sread', 0, 0), ('print_char', 0, 0),
        ('print_num', 0, 0), ('random', 1, 0), ('push', 0, 0),
        ('pull', 0, 0), ('split_window', 0, 0), ('set_window', 0, 0),
        ('call_vs2', 1, 0), ('erase_window', 0, 0), ('erase_line', 0, 0),
        ('set_cursor', 0, 0), ('get_cursor', 0, 0),
        ('set_text_style', 0, 0), ('buffer_mode', 0, 0),
        ('output_stream', 0, 0), ('input_stream', 0, 0),
        ('sound_effect', 0, 0), ('read_char', 1, 0), ('scan_table', 1, 1),
        ('not', 1, 0), ('call_vn', 0, 0), ('call_vn2', 0, 0),
        ('tokenise', 0, 0), ('encode_text', 0, 0), ('copy_table', 0, 0),
        ('print_table', 0, 0), ('check_arg_count', 0, 1)]):
    OPS[name] = ('VAR', n, st, br)
OPS['aread'] = ('VAR', 4, 1, 0)
for n, name, st in [(0, 'save', 1), (1, 'restore', 1), (2, 'log_shift', 1),
                    (3, 'art_shift', 1), (4, 'set_font', 1),
                    (9, 'save_undo', 1), (10, 'restore_undo', 1),
                    (11, 'print_unicode', 0), (12, 'check_unicode', 1)]:
    OPS[name] = ('EXT', n, st, 0)

A0 = 'abcdefghijklmnopqrstuvwxyz'
A1 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ'
A2 = ' \n0123456789.,!?_#\'"/\\-:()'


def zchars(text):
    out = []
    for ch in text:
        if ch == ' ':
            out.append(0)
        elif ch in A0:
            out.append(6 + A0.index(ch))
        elif ch in A1:
            out += [4, 6 + A1.index(ch)]
        elif ch in A2 and A2.index(ch) >= 1:
            out += [5, 6 + A2.index(ch)]
        else:
            c = ord(ch)
            out += [5, 6, c >> 5, c & 31]
    return out


def encode(text, minwords=1):
    zc = zchars(text)
    while len(zc) % 3 or len(zc) < 3 * minwords:
        zc.append(5)
    out = bytearray()
    for i in range(0, len(zc), 3):
        w = zc[i] << 10 | zc[i + 1] << 5 | zc[i + 2]
        if i + 3 == len(zc):
            w |= 0x8000
        out += bytes([w >> 8, w & 0xFF])
    return bytes(out)


def dict_word(text, version):
    n = 6 if version == 3 else 9
    zc = zchars(text)[:n]
    zc += [5] * (n - len(zc))
    out = bytearray()
    for i in range(0, n, 3):
        w = zc[i] << 10 | zc[i + 1] << 5 | zc[i + 2]
        if i + 3 == n:
            w |= 0x8000
        out += bytes([w >> 8, w & 0xFF])
    return bytes(out)


class Label:
    def __init__(self, name=None):
        self.name = name
        self.addr = None   # offset within the routine


class Data:
    """An address in memory (an array); resolved when the story is built."""
    def __init__(self):
        self.addr = None


class String:
    def __init__(self, text):
        self.text = text
        self.addr = None


class Routine:
    def __init__(self, story, name, nlocals, init):
        self.story = story
        self.name = name
        self.nlocals = nlocals
        self.init = init or [0] * nlocals
        self.items = []     # bytes, or fixups
        self.addr = None
        self.pad_before = 0

    def label(self, lab):
        self.items.append(('label', lab))

    def raw(self, data):
        self.items.append(('bytes', bytes(data)))

    def op(self, name, *args, store=None, branch=None, on=True, text=None,
           ext=False):
        kind, num, st, br = OPS[name]
        v = self.story.version
        out = []
        types = []
        operands = []
        for a in args:
            if a == 'sp':
                types.append(2); operands.append(('b', 0))
            elif isinstance(a, tuple) and a[0] == 'l':
                types.append(2); operands.append(('b', a[1]))
            elif isinstance(a, tuple) and a[0] == 'g':
                types.append(2); operands.append(('b', 16 + a[1]))
            elif isinstance(a, (Routine, String)):
                types.append(0); operands.append(('packed', a))
            elif isinstance(a, Label):
                types.append(0); operands.append(('jump', a))
            elif isinstance(a, Data):
                types.append(0); operands.append(('data', a))
            elif isinstance(a, int) and 0 <= a <= 255:
                types.append(1); operands.append(('b', a))
            else:
                types.append(0); operands.append(('w', a & 0xFFFF))
        if kind == '2OP' and len(args) == 2 and all(t != 0 for t in types):
            b = num | (0x40 if types[0] == 2 else 0) | (0x20 if types[1] == 2 else 0)
            out.append(('b', b))
        elif kind == '1OP':
            assert len(args) == 1, name
            out.append(('b', 0x80 | types[0] << 4 | num))
        elif kind == '0OP':
            out.append(('b', 0xB0 | num))
        elif kind == 'EXT':
            out.append(('b', 0xBE))
            out.append(('b', num))
            out += self._types(types, 1)
        else:
            out.append(('b', (0xC0 if kind == '2OP' else 0xE0) | num))
            two = name in ('call_vs2', 'call_vn2')
            out += self._types(types, 2 if two else 1)
        out += operands
        if st:
            out.append(('b', self._var(store if store is not None else 'sp')))
        if br:
            out.append(('branch', branch, on))
        if text is not None:
            out.append(('bytes', encode(text)))
        self.items.extend(out)

    @staticmethod
    def _types(types, nbytes):
        t = list(types) + [3] * (4 * nbytes - len(types))
        res = []
        for i in range(nbytes):
            q = t[4 * i:4 * i + 4]
            res.append(('b', q[0] << 6 | q[1] << 4 | q[2] << 2 | q[3]))
        return res

    @staticmethod
    def _var(v):
        if v == 'sp':
            return 0
        if isinstance(v, tuple) and v[0] == 'l':
            return v[1]
        if isinstance(v, tuple) and v[0] == 'g':
            return 16 + v[1]
        return v

    def size_and_layout(self):
        """Offsets of labels; every item has a fixed size."""
        off = 1 + (2 * self.nlocals if self.story.version == 3 else 0)
        for it in self.items:
            k = it[0]
            if k == 'label':
                it[1].addr = off
            elif k == 'b':
                off += 1
            elif k in ('w', 'packed', 'jump', 'data'):
                off += 2
            elif k == 'branch':
                off += 2
            elif k == 'bytes':
                off += len(it[1])
        return off

    def emit(self):
        v = self.story.version
        out = bytearray([self.nlocals])
        if v == 3:
            for x in self.init:
                out += bytes([(x >> 8) & 0xFF, x & 0xFF])
        for it in self.items:
            k = it[0]
            if k == 'label':
                continue
            if k == 'b':
                out.append(it[1] & 0xFF)
            elif k == 'w':
                out += bytes([it[1] >> 8, it[1] & 0xFF])
            elif k == 'packed':
                p = self.story.pack(it[1].addr)
                out += bytes([p >> 8, p & 0xFF])
            elif k == 'data':
                out += bytes([it[1].addr >> 8, it[1].addr & 0xFF])
            elif k == 'jump':
                # jump's operand: offset from after the operand, + 2
                off = it[1].addr - (len(out) + 2) + 2
                out += bytes([(off >> 8) & 0xFF, off & 0xFF])
            elif k == 'branch':
                target, on = it[1], it[2]
                if target in (0, 1):
                    out += bytes([(0x80 if on else 0) | 0x40 | target])
                    out.append(0xB4)        # padding: a nop after the branch
                    # (keeps every branch 2 bytes; the nop is never run
                    # when the branch returns, and harmless otherwise)
                else:
                    off = target.addr - (len(out) + 2) + 2
                    off &= 0x3FFF
                    out += bytes([(0x80 if on else 0) | off >> 8, off & 0xFF])
            elif k == 'bytes':
                out += it[1]
        return bytes(out)


class Obj:
    def __init__(self, num, name, attrs, props, parent):
        self.num = num
        self.name = name
        self.attrs = attrs
        self.props = props      # {number: bytes}
        self.parent = parent
        self.sibling = 0
        self.child = 0


class Story:
    def __init__(self, version, release=1, serial=b'261206'):
        assert version in (3, 5, 1, 2, 4, 6, 7, 8)
        self.version = version
        self.release = release
        self.serial = serial
        self.routines = []
        self.strings = []
        self.objects = []
        self.words = []
        self.globals = [0] * 240
        self.arrays = []        # (label, bytes): in dynamic memory
        self.static_arrays = []
        self.main = None
        self.high_padding = 0   # bytes of filler before the code
        self.code_padding = {}  # routine -> filler bytes before it
        self.flags1 = 0
        self.term_chars = None
        self.file_padding = 0

    def routine(self, name, nlocals=0, init=None):
        r = Routine(self, name, nlocals, init)
        self.routines.append(r)
        return r

    def string(self, text):
        s = String(text)
        self.strings.append(s)
        return s

    def obj(self, name, attrs=(), props=None, parent=0):
        o = Obj(len(self.objects) + 1, name, set(attrs), props or {}, parent)
        self.objects.append(o)
        return o.num

    def array(self, data, static=False):
        lab = Data()
        (self.static_arrays if static else self.arrays).append((lab, bytes(data)))
        return lab

    def pack(self, addr):
        return addr // (2 if self.version <= 3 else 4)

    def align(self):
        return 2 if self.version <= 3 else 4

    def build(self):
        v = self.version
        mem = bytearray(64)
        # abbreviations: 96 zero words (no abbreviations used)
        abbrev = len(mem)
        mem += bytes(192)
        # object table
        ndef = 31 if v <= 3 else 63
        objtab = len(mem)
        mem += bytes(2 * ndef)
        esize = 9 if v <= 3 else 14
        for o in self.objects:
            if o.parent:
                p = self.objects[o.parent - 1]
                o.sibling = p.child
                p.child = o.num
        entries = len(mem)
        mem += bytes(esize * len(self.objects))
        for o in self.objects:
            pt = len(mem)
            name = encode(o.name) if o.name else b''
            mem.append(len(name) // 2)
            mem += name
            for pn in sorted(o.props, reverse=True):
                data = o.props[pn]
                if v <= 3:
                    mem.append((len(data) - 1) << 5 | pn)
                elif len(data) <= 2:
                    mem.append((0x40 if len(data) == 2 else 0) | pn)
                else:
                    mem += bytes([0x80 | pn, 0x80 | (len(data) & 0x3F)])
                mem += data
            mem.append(0)
            e = entries + esize * (o.num - 1)
            nattr = 4 if v <= 3 else 6
            for a in o.attrs:
                mem[e + a // 8] |= 0x80 >> (a % 8)
            if v <= 3:
                mem[e + 4:e + 7] = bytes([o.parent, o.sibling, o.child])
                mem[e + 7:e + 9] = bytes([pt >> 8, pt & 0xFF])
            else:
                for i, x in enumerate((o.parent, o.sibling, o.child)):
                    mem[e + 6 + 2 * i:e + 8 + 2 * i] = bytes([x >> 8, x & 0xFF])
                mem[e + 12:e + 14] = bytes([pt >> 8, pt & 0xFF])
        # globals
        globs = len(mem)
        for g in self.globals:
            if isinstance(g, Data):
                g = 0
            mem += bytes([(g >> 8) & 0xFF, g & 0xFF])
        glob_labels = [(i, g) for i, g in enumerate(self.globals)
                       if isinstance(g, Data)]
        for lab, data in self.arrays:
            if len(mem) % 2:
                mem.append(0)
            lab.addr = len(mem)
            mem += data
        if self.term_chars is not None:
            term = len(mem)
            mem += bytes(self.term_chars) + b'\0'
        if len(mem) % 2:
            mem.append(0)
        static = len(mem)
        # dictionary (static)
        dic = len(mem)
        seps = b'.,"'
        mem.append(len(seps))
        mem += seps
        elen = 7 if v <= 3 else 9
        mem.append(elen)
        words = sorted(set(self.words), key=lambda w: dict_word(w, v))
        mem += bytes([len(words) >> 8, len(words) & 0xFF])
        for w in words:
            ent = dict_word(w, v)
            mem += ent + bytes(elen - len(ent))
        for lab, data in self.static_arrays:
            if len(mem) % 2:
                mem.append(0)
            lab.addr = len(mem)
            mem += data
        # high memory
        while len(mem) % 8:
            mem.append(0)
        high = len(mem)
        # main first: the start PC is a 16-bit header word
        order = [self.main] + [r for r in self.routines if r is not self.main]
        for r in order:
            if r is not self.main:
                if self.high_padding:
                    mem += bytes(self.high_padding)
                    self.high_padding = 0
                mem += bytes(self.code_padding.get(r.name, 0))
            while len(mem) % self.align():
                mem.append(0)
            r.addr = len(mem)
            mem += bytes(r.size_and_layout())
        for s in self.strings:
            while len(mem) % self.align():
                mem.append(0)
            s.addr = len(mem)
            mem += encode(s.text)
        for r in self.routines:
            code = r.emit()
            mem[r.addr:r.addr + len(code)] = code
        mem += bytes(self.file_padding)
        while len(mem) % (2 if v <= 3 else 4):
            mem.append(0)
        for i, g in glob_labels:
            a = globs + 2 * i
            mem[a:a + 2] = bytes([g.addr >> 8, g.addr & 0xFF])
        # header
        h = mem
        h[0] = v
        h[1] = self.flags1
        h[2:4] = bytes([self.release >> 8, self.release & 0xFF])
        def w(a, x):
            h[a:a + 2] = bytes([(x >> 8) & 0xFF, x & 0xFF])
        w(4, high)
        start = self.main.addr + 1 + (2 * self.main.nlocals if v <= 3 else 0)
        w(6, start)
        w(8, dic)
        w(0xA, objtab)
        w(0xC, globs)
        w(0xE, static)
        h[0x12:0x18] = self.serial
        w(0x18, abbrev)
        w(0x1A, len(mem) // (2 if v <= 3 else 4))
        if self.term_chars is not None:
            w(0x2E, term)
        w(0x1C, sum(mem[0x40:]) & 0xFFFF)
        return bytes(mem)
