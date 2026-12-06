#!/usr/bin/env python3
"""stories.py - build z16's diagnostic stories into DIR.

Each story checks one area and prints what it found; tests/host.sh and
tests/run.sh compare the output (or the exit status, or the screen).
Independently authored for z16 (MIT).

    stories.py DIR
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zasm import Story, Label   # noqa: E402

L = lambda n: ('l', n)          # noqa: E731
G = lambda n: ('g', n)          # noqa: E731


def hello(v):
    s = Story(v)
    m = s.routine('main')
    m.op('print', text='Hello from a V%d story.' % v)
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def recurse(depth):
    """R(n) = n ? R(n-1) + 1 : 0, printed; deep enough to fail if asked."""
    s = Story(5)
    r = s.routine('r', nlocals=1)
    done = Label()
    r.op('jz', L(1), branch=done)
    r.op('sub', L(1), 1, store='sp')
    r.op('call_vs', r, 'sp', store='sp')
    r.op('add', 'sp', 1, store='sp')
    r.op('ret_popped')
    r.label(done)
    r.op('ret', 0)
    m = s.routine('main')
    m.op('call_vs', r, depth, store='sp')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def stack_overflow():
    s = Story(5)
    m = s.routine('main')
    top = Label()
    m.label(top)
    m.op('push', 1)
    m.op('jump', top)
    s.main = m
    return s


def stack_underflow():
    s = Story(5)
    m = s.routine('main')
    m.op('add', 'sp', 'sp', store='sp')
    m.op('quit')
    s.main = m
    return s


def illegal(v, raw):
    s = Story(v)
    m = s.routine('main')
    m.op('print', text='before')
    m.op('new_line')
    m.raw(raw)
    m.op('quit')
    s.main = m
    return s


def bad_write():
    s = Story(5)
    m = s.routine('main')
    m.op('storeb', 0x3FF0, 0, 1)        # beyond dynamic memory
    m.op('quit')
    s.main = m
    s.file_padding = 0x4000
    return s


def div_zero():
    s = Story(5)
    m = s.routine('main')
    m.op('div', 1, 0, store='sp')
    m.op('quit')
    s.main = m
    return s


def arith():
    """Signed division and remainder corner cases on a real 8086."""
    s = Story(5)
    m = s.routine('main')
    for a, b in [(-32768, -1), (-32768, 1), (-32768, 2), (7, -2), (-7, 2),
                 (-7, -2), (32767, -1)]:
        m.op('div', a, b, store='sp')
        m.op('print_num', 'sp')
        m.op('print_char', ord(' '))
        m.op('mod', a, b, store='sp')
        m.op('print_num', 'sp')
        m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def big(v):
    """Code and strings far beyond 64 KiB, crossing cache pages.

    V5: about 240 KiB; V3: about 120 KiB.  Routines sit just before
    512-byte page boundaries so instructions straddle them, strings
    straddle them too, and a static table is read across one.
    """
    s = Story(v)
    texts = ['String number %d, which is long enough to cross a page: %s.'
             % (i, 'abcdefghij' * 4) for i in range(6)]
    strs = [s.string(t) for t in texts]
    tab = s.array(bytes(range(256)) * 8, static=True)   # 2 KiB
    m = s.routine('main')
    subs = []
    for i in range(6):
        r = s.routine('sub%d' % i, nlocals=2)
        r.op('print_paddr', strs[i])
        r.op('new_line')
        r.op('add', L(1), L(2), store='sp')
        r.op('ret_popped')
        subs.append(r)
    for i, r in enumerate(subs):
        m.op('call_vs', r, 1000 * i, i, store='sp')
        m.op('print_num', 'sp')
        m.op('new_line')
    m.op('loadw', tab, 255, store='sp')     # bytes 510, 511 of the table
    m.op('print_num', 'sp')
    m.op('new_line')
    ok = Label()
    m.op('verify', branch=ok)
    m.op('print', text='verify failed')
    m.op('new_line')
    m.op('quit')
    m.label(ok)
    m.op('print', text='verify ok')
    m.op('new_line')
    m.op('quit')
    s.main = m
    # spread the routines through high memory, each ending near a page end
    if v == 5:
        s.high_padding = 0x20000
        gap = 0x3000
    else:
        s.high_padding = 0x10000
        gap = 0x1800
    for i in range(6):
        s.code_padding['sub%d' % i] = gap - 7
    s.file_padding = 0
    return s


def objects(v):
    s = Story(v)
    room = s.obj('room', attrs=[1], props={4: b'\x00\x05', 3: b'\x07'})
    box = s.obj('box', attrs=[2, 30], props={5: b'\x12\x34'}, parent=room)
    ball = s.obj('ball', props={6: b'\x01\x02\x03\x04'}, parent=box)
    m = s.routine('main')

    def num(x):
        m.op('print_num', x)
        m.op('print_char', ord(' '))

    m.op('print_obj', box)
    m.op('print_char', ord(' '))
    m.op('get_parent', box, store='sp'); num('sp')
    m.op('get_child', box, store='sp', branch=Label('x1'), on=False)
    num('sp')
    m.op('get_sibling', box, store='sp', branch=Label('x2'), on=False)
    num('sp')
    m.op('new_line')
    m.op('get_prop', room, 4, store='sp'); num('sp')
    m.op('get_prop', room, 3, store='sp'); num('sp')
    m.op('get_prop', room, 9, store='sp'); num('sp')    # default: 0
    m.op('get_prop_addr', ball, 6, store=G(0))
    m.op('get_prop_len', G(0), store='sp'); num('sp')
    m.op('get_next_prop', room, 0, store='sp'); num('sp')
    m.op('get_next_prop', room, 4, store='sp'); num('sp')
    m.op('get_next_prop', room, 3, store='sp'); num('sp')
    m.op('new_line')
    m.op('put_prop', box, 5, 999)
    m.op('get_prop', box, 5, store='sp'); num('sp')
    m.op('set_attr', ball, 7)
    t = Label()
    m.op('test_attr', ball, 7, branch=t)
    m.op('print', text='attr-not-set ')
    m.label(t)
    m.op('clear_attr', box, 30)
    t2 = Label()
    m.op('test_attr', box, 30, branch=t2, on=False)
    m.op('print', text='attr-not-cleared ')
    m.label(t2)
    m.op('insert_obj', ball, room)
    m.op('get_child', room, store='sp', branch=Label('x3'), on=False)
    num('sp')
    m.op('get_sibling', ball, store='sp', branch=Label('x4'), on=False)
    num('sp')
    m.op('remove_obj', box)
    m.op('get_sibling', ball, store='sp', branch=Label('x5'), on=False)
    num('sp')
    m.op('get_parent', box, store='sp'); num('sp')
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def fix_dangling(s):
    """Point any unplaced branch Labels at the next instruction."""
    for r in s.routines:
        new = []
        for it in r.items:
            new.append(it)
            if it[0] == 'branch' and hasattr(it[1], 'addr') and \
                    it[1].addr is None and it[1] not in \
                    [x[1] for x in r.items if x[0] == 'label']:
                new.append(('label', it[1]))
        r.items = new
    return s


def windows():
    """Windows, styles and colours, checked from the screen dump."""
    s = Story(5)
    m = s.routine('main')
    m.op('set_colour', 9, 6)            # white on blue
    m.op('erase_window', -1)
    m.op('split_window', 3)
    m.op('set_window', 1)
    m.op('set_text_style', 1)           # reverse
    m.op('set_cursor', 1, 1)
    m.op('print', text='UPPER-REVERSE')
    m.op('set_text_style', 0)
    m.op('set_cursor', 2, 10)
    m.op('set_text_style', 2)           # bold
    m.op('print', text='BOLD@2,10')
    m.op('set_text_style', 0)
    m.op('set_cursor', 3, 70)
    m.op('print', text='WRAPS-NOT')
    m.op('set_window', 0)
    for i in range(30):                 # scrolling with an upper window
        m.op('print', text='line ')
        m.op('print_num', i)
        m.op('new_line')
    m.op('set_colour', 3, 2)            # red on black
    m.op('print', text='RED-ON-BLACK')
    m.op('new_line')
    m.op('set_colour', 5, 4)            # yellow on green
    m.op('print', text='YELLOW-ON-GREEN')
    m.op('new_line')
    m.op('set_colour', 1, 1)            # defaults
    m.op('set_text_style', 4)           # italic
    m.op('print', text='ITALIC')
    m.op('set_text_style', 0)
    m.op('new_line')
    m.op('print', text='erase>')
    m.op('print', text='GONE')
    m.op('set_window', 1)
    m.op('set_cursor', 2, 1)
    m.op('erase_line', 1)
    m.op('set_window', 0)
    m.op('read_char', 1, store='sp')
    m.op('quit')
    s.main = m
    return s


def input_story():
    """read_char codes, terminating characters and timed input."""
    s = Story(5)
    s.words = ['hello', 'world']
    s.term_chars = [133, 129]           # F1, cursor up
    text = s.array(bytes([40]) + bytes(41))
    parse = s.array(bytes([8]) + bytes(33))
    s.globals[0] = 0
    tick = s.routine('tick')
    t_done = Label()
    tick.op('inc', 0x10)                # global 0: ticks seen
    tick.op('print', text='[tick]')
    tick.op('jl', G(0), 2, branch=t_done)
    tick.op('rtrue')
    tick.label(t_done)
    tick.op('rfalse')
    m = s.routine('main')
    for _ in range(3):
        m.op('read_char', 1, store='sp')
        m.op('print', text='char ')
        m.op('print_num', 'sp')
        m.op('new_line')
    # a line ended by Enter, then one ended by F1
    for _ in range(2):
        m.op('print', text='>')
        m.op('storeb', text, 1, 0)      # no preloaded input
        m.op('aread', text, parse, store='sp')
        m.op('print', text='term ')
        m.op('print_num', 'sp')
        m.op('print', text=' words ')
        m.op('loadb', parse, 1, store='sp')
        m.op('print_num', 'sp')
        m.op('print', text=' first ')
        m.op('loadw', parse, 1, store='sp')
        z = Label()
        m.op('jz', 'sp', branch=z, on=True)
        m.op('print', text='known')
        m.label(z)
        m.op('new_line')
    # timed: the routine stops input after two timeouts
    m.op('print', text='>')
    m.op('storeb', text, 1, 0)
    m.op('aread', text, parse, 10, tick, store='sp')
    m.op('new_line')
    m.op('print', text='timed term ')
    m.op('print_num', 'sp')
    m.op('print', text=' ticks ')
    m.op('print_num', G(0))
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def save5():
    """V5 save, restore and undo of globals and the stack."""
    s = Story(5)
    m = s.routine('main', nlocals=0)
    restored = Label()
    m.op('store', 0x10, 11)
    m.op('push', 77)
    m.op('save', store=G(1))
    m.op('je', G(1), 2, branch=restored)
    m.op('print', text='save result ')
    m.op('print_num', G(1))
    m.op('new_line')
    m.op('store', 0x10, 22)
    m.op('restore', store=G(1))
    m.op('print', text='restore failed ')
    m.op('print_num', G(1))
    m.op('new_line')
    m.op('print', text='g0 ')
    m.op('print_num', G(0))
    m.op('new_line')
    m.op('quit')
    m.label(restored)
    m.op('print', text='restored g0 ')
    m.op('print_num', G(0))
    m.op('print', text=' stack ')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def tables():
    """copy_table, scan_table, print_table, output stream 3, encode."""
    s = Story(5)
    buf = s.array(bytes(64))
    src = s.array(b'ABCDEFGH')
    m = s.routine('main')
    m.op('copy_table', src, buf, 8)
    m.op('scan_table', ord('E'), buf, 8, 0x01, store='sp',
         branch=Label('f'), on=False)
    m.op('sub', 'sp', buf, store='sp')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('print_table', buf, 4, 2, 0)
    m.op('new_line')
    m.op('output_stream', 3, buf)
    m.op('print', text='captured')
    m.op('output_stream', -3)
    m.op('loadw', buf, 0, store='sp')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def preload():
    """V5 preloaded input of 200, 201 and 255 characters (F4)."""
    s = Story(5)
    text = s.array(bytes([255]) + bytes(256))
    parse = s.array(bytes([8]) + bytes(33))
    m = s.routine('main')
    for n in (200, 201, 255):
        fill = Label()
        m.op('store', 0x11, 0)                  # global 1: index
        m.label(fill)
        m.op('mod', G(1), 26, store='sp')
        m.op('add', 'sp', ord('a'), store='sp')
        m.op('add', G(1), 2, store=G(0))
        m.op('storeb', text, G(0), 'sp')
        filled = Label()
        m.op('inc_chk', 0x11, n - 1, branch=filled)
        m.op('jump', fill)
        m.label(filled)
        m.op('storeb', text, 1, n)
        m.op('aread', text, parse, store='sp')
        m.op('print', text='len ')
        m.op('loadb', text, 1, store='sp')
        m.op('print_num', 'sp')
        m.op('print', text=' last ')
        m.op('loadb', text, 1, store=G(0))
        m.op('add', G(0), 1, store=G(0))
        m.op('loadb', text, G(0), store='sp')
        m.op('print_char', 'sp')
        m.op('new_line')
    m.op('print', text='preload done')
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def undo5():
    """Undo history across restart and restore (F6). The first letter
    of the first line picks the test:
      r: save_undo, restart; then u: restore_undo must fail
      s: save_undo, save, restore; a restore that worked leaves no undo,
         one that failed keeps it"""
    s = Story(5)
    text = s.array(bytes([20]) + bytes(21))
    parse = s.array(bytes([4]) + bytes(17))
    m = s.routine('main')
    undone, restored, t_s, t_u = Label(), Label(), Label(), Label()
    m.op('print', text='>')
    m.op('storeb', text, 1, 0)
    m.op('aread', text, parse, store='sp')
    m.op('loadb', text, 2, store=G(0))
    m.op('je', G(0), ord('s'), branch=t_s)
    m.op('je', G(0), ord('u'), branch=t_u)
    # r: save_undo, restart
    m.op('save_undo', store=G(1))
    m.op('je', G(1), 2, branch=undone)
    m.op('print', text='saved, restarting')
    m.op('new_line')
    m.op('restart')
    m.label(t_u)
    m.op('restore_undo', store='sp')
    m.op('print', text='restore_undo ')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('quit')
    m.label(t_s)
    m.op('save_undo', store=G(1))
    m.op('je', G(1), 2, branch=undone)
    m.op('save', store=G(2))
    m.op('je', G(2), 2, branch=restored)
    m.op('restore', store=G(3))
    m.op('print', text='restore failed')
    m.op('new_line')
    m.op('restore_undo', store='sp')
    m.op('print', text='restore_undo ')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('quit')
    m.label(restored)
    m.op('print', text='restored')
    m.op('new_line')
    m.op('restore_undo', store='sp')
    m.op('print', text='restore_undo ')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('quit')
    m.label(undone)
    m.op('print', text='undo ok')
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def wrap5():
    """Story-controlled buffers whose 16-bit addresses would wrap past
    $FFFF to the header (F7). The story is just over 64 KiB, with 20 at
    $FFFE and $FFFF (read as a buffer's capacity). The first letter of
    the first line picks the test:
      o: output stream 3 to a table at $FFFE
      n: output stream 3 to a table at the end of dynamic memory
      r: aread into a text buffer at $FFFF (its text from $0000 on)
      t: tokenise into a parse buffer at $FFFE (its entries from $0000)
      e: copy_table into the end of dynamic memory
    Each must stop with a fatal error, the header untouched."""
    def build(dyn_end):
        s = Story(5)
        s.words = ['hello', 'world']
        text = s.array(bytes([20]) + bytes(21))
        parse = s.array(bytes([4]) + bytes(17))
        s.file_padding = 0x10000
        m = s.routine('main')
        tests = {c: Label() for c in 'onrte'}
        done = Label()
        m.op('print', text='>')
        m.op('storeb', text, 1, 0)
        m.op('aread', text, parse, store='sp')
        m.op('loadb', text, 2, store=G(0))
        for c, lab in tests.items():
            m.op('je', G(0), ord(c), branch=lab)
        m.op('quit')
        m.label(tests['o'])
        m.op('output_stream', 3, 0xFFFE)
        m.op('print', text='wrapped')
        m.op('output_stream', -3)
        m.op('jump', done)
        m.label(tests['n'])
        m.op('output_stream', 3, dyn_end - 3)
        m.op('print', text='overflowing')
        m.op('output_stream', -3)
        m.op('jump', done)
        m.label(tests['r'])
        m.op('print', text='type: ')
        m.op('aread', 0xFFFF, 0, store='sp')
        m.op('jump', done)
        m.label(tests['t'])
        m.op('tokenise', text, 0xFFFE)
        m.op('jump', done)
        m.label(tests['e'])
        m.op('copy_table', text, dyn_end - 4, 8)
        m.label(done)
        m.op('print', text='survived, version ')
        m.op('loadb', 0, 0, store='sp')
        m.op('print_num', 'sp')
        m.op('new_line')
        m.op('quit')
        s.main = m
        return s
    s = build(0x1234)
    fix_dangling(s)
    data = s.build()
    dyn_end = data[0xE] << 8 | data[0xF]
    s = build(dyn_end)
    fix_dangling(s)
    data = bytearray(s.build())
    assert len(data) > 0x10000 and (data[0xE] << 8 | data[0xF]) == dyn_end
    data[0xFFFE] = data[0xFFFF] = 20
    return bytes(data)


def aux5():
    """V5 auxiliary save of an 8-byte table, then its restore into
    another table, printed (F1, F2)."""
    s = Story(5)
    tab = s.array(b'ABCDEFGH')
    tab2 = s.array(bytes(8))
    name = s.array(bytes([8]) + b'TEST.AUX')
    m = s.routine('main')
    m.op('save', tab, 8, name, store=G(1))
    m.op('print', text='aux save ')
    m.op('print_num', G(1))
    m.op('new_line')
    m.op('restore', tab2, 8, name, store=G(2))
    m.op('print', text='aux restore ')
    m.op('print_num', G(2))
    m.op('print', text=' ')
    m.op('print_table', tab2, 8, 1, 0)
    m.op('new_line')
    m.op('quit')
    s.main = m
    return s


def nest(v):
    """A save three routines deep, for Quetzal interoperability (F8).
    It restores first; if that fails, main (stack: 99) calls a(1000)
    (locals 1000 222 -, stack 11 12), which calls b(333) (locals 333 444,
    stack 21), which calls c (local 555, stack 31 32), which saves.
    After the save, or a restore landing there, each frame prints its
    locals and stack as it returns: the expected lines are
      c R 555 32 31     (R: V5 save result, 1 saved, 2 restored)
      b 333 444 7 21
      a 1000 222 8 12 11
      main 99"""
    s = Story(v)
    L = lambda n: ('l', n)
    c = s.routine('c', nlocals=1)
    b = s.routine('b', nlocals=2)
    a = s.routine('a', nlocals=3)
    m = s.routine('main')
    ok, failed = Label(), Label()
    if v == 3:
        m.op('restore_v3', branch=Label('never'))
        m.label(Label('never'))
    else:
        m.op('restore', store=G(1))
    m.op('print', text='no restore')
    m.op('new_line')
    m.op('push', 99)
    m.op('call_vs', a, 1000, store=G(2))
    m.op('print', text='main ')
    m.op('print_num', 'sp')
    m.op('new_line')
    m.op('quit')

    a.op('push', 11)
    a.op('push', 12)
    a.op('store', 2, 222)
    a.op('call_vs', b, 333, store=L(3))
    a.op('print', text='a ')
    for x in (L(1), L(2), L(3), 'sp', 'sp'):
        a.op('print_num', x)
        a.op('print', text=' ')
    a.op('new_line')
    a.op('ret', 9)

    b.op('store', 2, 444)
    b.op('push', 21)
    b.op('call_vs', c, store='sp')
    b.op('print', text='b ')
    for x in (L(1), L(2), 'sp', 'sp'):
        b.op('print_num', x)
        b.op('print', text=' ')
    b.op('new_line')
    b.op('ret', 8)

    c.op('store', 1, 555)
    c.op('push', 31)
    c.op('push', 32)
    if v == 3:
        c.op('save_v3', branch=ok)
        c.op('jump', failed)
        c.label(ok)
        c.op('print', text='c R ')
    else:
        c.op('save', store=G(3))
        c.op('jz', G(3), branch=failed)
        c.op('print', text='c ')
        c.op('print_num', G(3))
        c.op('print', text=' ')
    for x in (L(1), 'sp', 'sp'):
        c.op('print_num', x)
        c.op('print', text=' ')
    c.op('new_line')
    c.op('ret', 7)
    c.label(failed)
    c.op('print', text='save failed')
    c.op('new_line')
    c.op('quit')
    s.main = m
    return s


def set_length(data, n, v):
    """DATA cut to N bytes, with the header's file length saying so."""
    unit = 2 if v == 3 else 4
    assert n % unit == 0
    data = bytearray(data[:n])
    data[0x1A:0x1C] = bytes([(n // unit) >> 8, (n // unit) & 0xFF])
    return bytes(data)


def past_end(whole_page=False):
    """The story ends inside its last instruction: the operand of a
    jump lies past the end of the story, in the last page (F5); with
    WHOLE_PAGE, the story fills that page exactly."""
    s = Story(3)
    m = s.routine('main')
    m.op('print', text='before')
    m.op('new_line')
    s.main = m
    data = s.build()
    data = data.rstrip(b'\0')
    # nops up to the jump (1OP, large constant) as the last byte, its
    # operand cut off
    pad = (-len(data) - 1) % 512 if whole_page else (len(data) % 2 == 0)
    data += bytes([0xB4] * pad) + bytes([0x8C])
    return set_length(data, len(data), 3)


def read_end(word):
    """loadb at the story's length, or loadw straddling its last byte,
    in a story too small to fill its last page (F5)."""
    def build(addr):
        s = Story(5)
        m = s.routine('main')
        m.op('print', text='before')
        m.op('new_line')
        if word:                        # the word at ADDR
            m.op('loadw', addr, 0, store='sp')
        else:                           # the byte at ADDR
            m.op('loadb', 0, addr, store='sp')
        m.op('print', text='read past the end: ')
        m.op('print_num', 'sp')
        m.op('new_line')
        m.op('quit')
        s.main = m
        return s.build()
    n = len(build(0x1234))
    n += -n % 4
    return set_length(build(n - 1 if word else n).ljust(n, b'\0'), n, 5)


def header_variant(base, offset, value):
    data = bytearray(base)
    data[offset] = value
    return bytes(data)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    stories = {
        'hello3.z3': hello(3),
        'hello5.z5': hello(5),
        'recurse.z5': recurse(100),
        'deep.z5': recurse(1000),
        'stackov.z5': stack_overflow(),
        'underflw.z5': stack_underflow(),
        'illegal3.z3': illegal(3, [0x00, 0x00, 0x00]),   # 2OP:0
        'v5op.z3': illegal(3, [0xF9, 0xFF]),            # call_vn in V3
        'badwrite.z5': bad_write(),
        'divzero.z5': div_zero(),
        'arith.z5': arith(),
        'big5.z5': big(5),
        'big3.z3': big(3),
        'objects3.z3': objects(3),
        'objects5.z5': objects(5),
        'windows.z5': windows(),
        'input.z5': input_story(),
        'save5.z5': save5(),
        'tables.z5': tables(),
        'preload.z5': preload(),
        'undo5.z5': undo5(),
        'aux5.z5': aux5(),
        'nest3.z3': nest(3),
        'nest5.z5': nest(5),
    }
    for name, s in stories.items():
        fix_dangling(s)
        data = s.build()
        open(os.path.join(out, name), 'wb').write(data)
    base = open(os.path.join(out, 'hello5.z5'), 'rb').read()
    bad = {
        'ver6.z5': header_variant(base, 0, 6),
        'ver4.z5': header_variant(base, 0, 4),
        'ver8.z5': header_variant(base, 0, 8),
        'ver0.z5': header_variant(base, 0, 0),
        'trunc.z5': base[:len(base) // 2],
        'tiny.z5': base[:40],
        'badstat.z5': header_variant(header_variant(base, 0xE, 0xFF),
                                     0xF, 0xF0),
        'badglob.z5': header_variant(base, 0xC, 0xF0),
    }
    bad['wrap5.z5'] = wrap5()
    bad['pastend3.z3'] = past_end()
    bad['pastpg3.z3'] = past_end(True)
    bad['rbend5.z5'] = read_end(False)
    bad['rwend5.z5'] = read_end(True)
    for name, data in bad.items():
        open(os.path.join(out, name), 'wb').write(data)
    open(os.path.join(out, 'empty.z5'), 'wb').write(b'')


main()
