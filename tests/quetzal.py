#!/usr/bin/env python3
"""quetzal.py - inspect Quetzal save files, and make broken ones.

    quetzal.py info SAVE               the chunks, one per line
    quetzal.py umem STORY SAVE OUT     OUT: SAVE with CMem as UMem
    quetzal.py bad KIND SAVE OUT       OUT: SAVE broken in one way
    quetzal.py kinds                   the KINDs, and what they break

For z16's restore tests (tests/host.sh, tests/run.sh): every broken
file must be refused with the game left as it was; umem and anno files
must restore. Part of z16 (MIT).
"""
import struct
import sys


def chunks(data):
    """[(id, body)] of a Quetzal file, which must be well formed."""
    assert data[:4] == b'FORM' and data[8:12] == b'IFZS', 'not Quetzal'
    end = 8 + struct.unpack('>I', data[4:8])[0]
    out, pos = [], 12
    while pos < end:
        cid, n = data[pos:pos + 4], struct.unpack('>I', data[pos + 4:pos + 8])[0]
        out.append((cid, data[pos + 8:pos + 8 + n]))
        pos += 8 + n + (n & 1)
    return out


def chunk_bytes(cid, body, pad=True, length=None):
    n = len(body) if length is None else length
    return cid + struct.pack('>I', n) + body + (b'\0' if pad and len(body) & 1 else b'')


def form(parts, length=None):
    body = b'IFZS' + b''.join(parts)
    return b'FORM' + struct.pack('>I', len(body) if length is None else length) + body


def rebuild(cs):
    return form([chunk_bytes(c, b) for c, b in cs])


def umem(story, data):
    """SAVE's CMem chunk decoded (XOR with the story) into UMem."""
    dyn = story[0xE] << 8 | story[0xF]
    out = []
    for cid, body in chunks(data):
        if cid == b'CMem':
            mem, i, k = bytearray(story[:dyn]), 0, 0
            while k < len(body):
                b = body[k]
                k += 1
                if b == 0:
                    i += body[k] + 1
                    k += 1
                else:
                    mem[i] ^= b
                    i += 1
            cid, body = b'UMem', bytes(mem)
        out.append((cid, body))
    return rebuild(out)


def find(cs, cid):
    return [i for i, (c, _) in enumerate(cs) if c == cid][0]


def bad(kind, data):
    cs = chunks(data)
    m = find(cs, b'CMem')
    if kind == 'form-long':         # the FORM claims more than the file
        return data[:4] + struct.pack('>I', len(data)) + data[8:]
    if kind == 'form-wrap':         # a FORM length that wraps if added
        return data[:4] + struct.pack('>I', 0xFFFFFFF8) + data[8:]
    if kind == 'cut':               # the file cut short in CMem
        return data[:len(data) // 2]
    if kind == 'chunk-wrap':        # a chunk length that wraps if added
        parts = [chunk_bytes(c, b, length=0xFFFFFFF0 if i == m else None)
                 for i, (c, b) in enumerate(cs)]
        return form(parts)
    if kind == 'chunk-long':        # a chunk longer than the FORM's rest
        parts = [chunk_bytes(c, b) for c, b in cs]
        last = cs[-1]
        parts[-1] = chunk_bytes(last[0], last[1], length=len(last[1]) + 2)
        return form(parts)
    if kind == 'no-pad':            # an odd chunk last, its pad left out
        parts = [chunk_bytes(c, b) for c, b in cs] + \
                [chunk_bytes(b'ANNO', b'odd', pad=False)]
        return form(parts)
    if kind == 'two-ifhd':
        return rebuild(cs + [cs[find(cs, b'IFhd')]])
    if kind == 'two-cmem':
        return rebuild(cs + [cs[m]])
    if kind == 'two-stks':
        return rebuild(cs + [cs[find(cs, b'Stks')]])
    if kind == 'cmem-long':         # decodes to more than dynamic memory
        cs[m] = (b'CMem', cs[m][1] + b'\0\xff' * 300)
        return rebuild(cs)
    if kind == 'cmem-dangling':     # ends inside a run of zeros
        cs[m] = (b'CMem', cs[m][1] + b'\0')
        return rebuild(cs)
    if kind == 'ifhd-long':         # IFhd is 13 bytes
        h = find(cs, b'IFhd')
        cs[h] = (b'IFhd', cs[h][1] + b'\0')
        return rebuild(cs)
    if kind == 'no-stks':
        return rebuild([x for x in cs if x[0] != b'Stks'])
    if kind == 'anno':              # valid: an extra chunk is skipped
        return rebuild(cs + [(b'ANNO', b'a z16 test')])
    raise SystemExit('unknown kind ' + kind)


KINDS = {
    'form-long': 'FORM length beyond the end of the file',
    'form-wrap': 'FORM length $FFFFFFF8',
    'cut': 'file cut short in the middle of CMem',
    'chunk-wrap': 'CMem length $FFFFFFF0',
    'chunk-long': 'last chunk 2 bytes longer than the FORM holds',
    'no-pad': 'odd-length chunk last, without its pad byte',
    'two-ifhd': 'IFhd twice',
    'two-cmem': 'CMem twice',
    'two-stks': 'Stks twice',
    'cmem-long': 'CMem decoding to more than dynamic memory',
    'cmem-dangling': 'CMem ending inside a run of zeros',
    'ifhd-long': 'IFhd of 14 bytes',
    'no-stks': 'no Stks chunk',
    'anno': '(valid) an extra ANNO chunk',
}


def main():
    a = sys.argv[1:]
    if a[:1] == ['info'] and len(a) == 2:
        for cid, body in chunks(open(a[1], 'rb').read()):
            print(cid.decode('latin-1'), len(body))
    elif a[:1] == ['umem'] and len(a) == 4:
        out = umem(open(a[1], 'rb').read(), open(a[2], 'rb').read())
        open(a[3], 'wb').write(out)
    elif a[:1] == ['bad'] and len(a) == 4:
        open(a[3], 'wb').write(bad(a[1], open(a[2], 'rb').read()))
    elif a == ['kinds']:
        for k, v in KINDS.items():
            print(k, '-', v)
    else:
        sys.exit(__doc__)


main()
