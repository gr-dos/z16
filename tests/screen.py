#!/usr/bin/env python3
"""Show or check a z16 screen dump (-S FILE): character, attribute pairs.

  screen.py DUMP [COLS]            print the text, then the attributes
  screen.py DUMP COLS --attrs      print only the attribute map (hex)
  screen.py DUMP COLS --row N      print row N's text
  screen.py DUMP COLS --cell R C   print the attribute of row R, column C
"""
import sys

def load(path, cols):
    data = open(path, 'rb').read()
    rows = len(data) // (2 * cols)
    return [[(data[2 * (r * cols + c)], data[2 * (r * cols + c) + 1])
             for c in range(cols)] for r in range(rows)]

def text(row):
    return bytes(ch for ch, _ in row).decode('cp437').rstrip()

def main():
    path = sys.argv[1]
    cols = int(sys.argv[2]) if len(sys.argv) > 2 else 80
    scr = load(path, cols)
    if '--row' in sys.argv:
        print(text(scr[int(sys.argv[sys.argv.index('--row') + 1])]))
    elif '--cell' in sys.argv:
        i = sys.argv.index('--cell')
        r, c = int(sys.argv[i + 1]), int(sys.argv[i + 2])
        print('%02X' % scr[r][c][1])
    elif '--attrs' in sys.argv:
        for row in scr:
            print(' '.join('%02X' % a for _, a in row))
    else:
        for row in scr:
            print(text(row))
        print('--- attributes (distinct per row)')
        for i, row in enumerate(scr):
            seen = []
            for _, a in row:
                if a not in seen:
                    seen.append(a)
            print('%2d: %s' % (i, ' '.join('%02X' % a for a in seen)))

main()
