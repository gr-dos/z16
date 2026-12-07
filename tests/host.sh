#!/bin/sh
#
# Host-build tests: the interpreter built with the host compiler
# (make host), so the VM is checked quickly and in depth before the
# DOS tests (tests/run.sh) check z16.exe itself on an emulated 8086.
#
# Needs python3 (tests/stories.py builds the diagnostic stories) and
# the fixtures of scripts/fetch-fixtures in build/fixtures.
#
# Usage: tests/host.sh [path/to/host/z16]
# Environment: KEEP=1 keeps the work directory; Z16_FIXTURES.

set -u

top=$(cd "$(dirname "$0")/.." && pwd)
z16=${1:-$top/build/host/z16}
fx=${Z16_FIXTURES:-$top/build/fixtures}

[ -x "$z16" ] || { echo "$z16 not found" >&2; exit 2; }
[ -f "$fx/zork1.z3" ] || { echo "fixtures missing: run scripts/fetch-fixtures" >&2; exit 2; }

work=$(mktemp -d "${TMPDIR:-/tmp}/hostz16.XXXXXX")
pass=0
fail=0
LC_ALL=C
export LC_ALL
unset GRSAVE                    # tested on its own, below
cd "$work" || exit 2
python3 "$top/tests/stories.py" "$work" || exit 2
cp "$fx"/*.z3 "$fx"/*.z5 .
# stories compiled with Inform 6 (make inform), when inform6 was found
inform=${Z16_INFORM_DIR:-$top/build/inform}
if [ -f "$inform/selftest.z3" ]; then
    cp "$inform"/*.z3 "$inform"/*.z5 .
elif [ "${Z16_INFORM:-0}" = 1 ]; then
    echo "Inform 6 stories missing (Z16_INFORM=1): run make inform" >&2
    exit 2
else
    echo "note: no Inform 6 stories (make inform), not tested"
fi

ok()     { pass=$((pass + 1)); }
not_ok() { echo "FAIL: $*"; fail=$((fail + 1)); }

# check NAME COMMAND...
check() {
    name=$1
    shift
    if "$@"; then ok; else not_ok "$name"; fi
}

# run NAME STATUS STDIN-FILE Z16-ARGS...: output in NAME.out, NAME.err
run() {
    _n=$1 _w=$2 _i=$3
    shift 3
    timeout 120 "$z16" "$@" < "$_i" > "$_n.out" 2> "$_n.err"
    _g=$?
    if [ "$_g" = "$_w" ]; then
        ok
    else
        not_ok "$_n: exit status $_g, expected $_w"
        sed 's/^/    /' "$_n.err" | head -5
    fi
}

# has NAME TEXT: NAME.out (or .err) contains TEXT
has() {
    if grep -qF -- "$2" "$1.out" "$1.err" 2>/dev/null; then
        ok
    else
        not_ok "$1: no '$2'"
    fi
}

# same NAME EXPECTED-TEXT: the whole output, ignoring trailing spaces
same() {
    printf '%s\n' "$2" | sed 's/ *$//' > "$1.want"
    sed 's/ *$//' "$1.out" > "$1.got"
    if cmp -s "$1.want" "$1.got"; then
        ok
    else
        not_ok "$1: output differs"
        diff "$1.want" "$1.got" | head -20 | sed 's/^/    /'
    fi
}

: > empty

# ------------------------------------------------------------------
# command line

run help 0 empty --help
has help "Usage: z16"
run version 0 empty --version
same version "z16 (dos-z16) $(cat "$top/VERSION")"
run badopt 1 empty --bogus
run nostory 1 empty
run twostories 1 empty a.z5 b.z5
run badnum 1 empty -c x hello5.z5
run nokeys 1 empty -k nosuch.key hello5.z5

# ------------------------------------------------------------------
# stories that cannot be loaded: exit status 2 and a reason

run missing 2 empty nosuch.z5
has missing "cannot open story file"
run empty 2 empty empty.z5
has empty "too short"
run tiny 2 empty tiny.z5
has tiny "too short"
run trunc 2 empty trunc.z5
has trunc "truncated"
run ver6 2 empty ver6.z5
has ver6 "Version 6 (graphical) stories are not supported"
run ver4 2 empty ver4.z5
has ver4 "unsupported Z-machine version 4"
run ver8 2 empty ver8.z5
has ver8 "unsupported Z-machine version 8"
run ver0 2 empty ver0.z5
has ver0 "not a Z-machine story file"
run badstat 2 empty badstat.z5
has badstat "static memory base"
run badglob 2 empty badglob.z5
has badglob "outside dynamic memory"

# ------------------------------------------------------------------
# diagnostic stories (tests/stories.py)

run hello3 0 empty hello3.z3
same hello3 "Hello from a V3 story."
run hello5 0 empty hello5.z5
same hello5 "Hello from a V5 story."
run recurse 0 empty recurse.z5
same recurse "100"
run deep 3 empty deep.z5
has deep "fatal error: too many nested calls"
run stackov 3 empty stackov.z5
has stackov "fatal error: stack overflow"
run underflw 3 empty underflw.z5
has underflw "fatal error: stack underflow"
run illegal3 3 empty illegal3.z3
has illegal3 "fatal error: illegal opcode"
has illegal3 "before"
run v5op 3 empty v5op.z3
has v5op "fatal error: illegal opcode"
run badwrite 3 empty badwrite.z5
has badwrite "fatal error: write outside dynamic memory"
run divzero 3 empty divzero.z5
has divzero "fatal error: division by zero"
# story-controlled buffers near $FFFF and the end of dynamic memory:
# fatal before any write, never a 16-bit wrap into the header
for t in o:"output stream 3 table outside" n:"output stream 3 table overflows" \
         r:"text buffer outside" t:"parse buffer outside" e:"copy_table outside"; do
    c=${t%%:*}
    printf '%s\nhello world\n' "$c" > wrap-$c.in
    run wrap-$c 3 wrap-$c.in wrap5.z5
    has wrap-$c "${t#*:} dynamic memory"
done

# the last page: nothing past the story's length is read or executed
for f in pastend3.z3 pastpg3.z3 rbend5.z5 rwend5.z5; do
    for c in 64 0; do
        run ${f%.*}-c$c 3 empty -c $c $f
        has ${f%.*}-c$c "fatal error: read past the end of the story"
    done
done
run arith 0 empty arith.z5
same arith "-32768 0
-32768 0
-16384 0
-3 1
-3 -1
3 -1
-32767 0"
run objects3 0 empty objects3.z3
same objects3 "box 1 3 0
5 7 0 4 4 3 0
999 3 2 0 0 "
run objects5 0 empty objects5.z5
cmp -s objects3.out objects5.out && ok || not_ok "objects5 differs from objects3"
run tables 0 empty tables.z5
same tables "4
ABCD
EFGH
8"
# preloaded input of 200, 201 and 255 characters: stream and screen
printf '\n\n\n' > enter3.in
run preload 0 enter3.in preload.z5
has preload "len 200 last r"
has preload "len 201 last s"
has preload "len 255 last u"
printf '\n\n\n' > enter3.keys
run preload-scr 0 empty -k enter3.keys -S preload.scr preload.z5
python3 "$top/tests/screen.py" preload.scr > preload.txt
check "preload in screen mode: all three reads" grep -q 'preload done' preload.txt
for c in 64 0; do
    for v in 3 5; do
        run big$v-c$c 0 empty -c $c big$v.z$v
        has big$v-c$c "5005"
        has big$v-c$c "-257"
        has big$v-c$c "verify ok"
    done
done

# ------------------------------------------------------------------
# third-party test suites

run czech 0 empty czech.z5
has czech "Passed: 406, Failed: 0"
echo all > all.in
run praxix 0 all.in -u 2 praxix.z5
has praxix "All tests passed."
run praxix-1undo 0 all.in praxix.z5
has praxix-1undo "2 tests failed overall: multiundo (2)."
run praxix-noundo 0 all.in -u 0 praxix.z5
has praxix-noundo "Interpreter claims to not support undo."
has praxix-noundo "All tests passed."

# ------------------------------------------------------------------
# input, windows and the status line (screen mode, -k and -S)

printf 'a\033\110\nhello world\nfoo\033\073\001\001' > input.keys
run input 0 empty -k input.keys -S input.scr input.z5
python3 "$top/tests/screen.py" input.scr > input.out
has input "char 97"
has input "char 129"
has input "char 13"
has input "term 13 words 2 first known"
has input "term 133 words 1 first"
has input "[tick][tick]"
has input "timed term 0 ticks 2"

printf 'x' > any.keys
cell() { python3 "$top/tests/screen.py" "$1" 80 --cell "$2" "$3"; }
row()  { python3 "$top/tests/screen.py" "$1" 80 --row "$2"; }
run windows 0 empty -k any.keys -S win.scr windows.z5
check "windows: reverse upper window" [ "$(cell win.scr 0 0)" = 71 ]
check "windows: erase in blue" [ "$(cell win.scr 0 40)" = 17 ]
check "windows: upper text" [ "$(row win.scr 0)" = UPPER-REVERSE ]
check "windows: set_cursor" [ "$(row win.scr 2 | sed 's/^ *//')" = WRAPS-NOT ]
check "windows: erase_line" [ -z "$(row win.scr 1)" ]
check "windows: red" [ "$(cell win.scr 21 0)" = 04 ]
check "windows: yellow on green" [ "$(cell win.scr 22 0)" = 2E ]
check "windows: italic plain in colour" [ "$(cell win.scr 23 0)" = 07 ]
run windows-mono 0 empty -m -k any.keys -S winm.scr windows.z5
check "mono: reverse" [ "$(cell winm.scr 0 0)" = 70 ]
check "mono: no colour" [ "$(cell winm.scr 21 0)" = 07 ]
check "mono: italic underlined" [ "$(cell winm.scr 23 0)" = 01 ]

printf 'open mailbox\n' > z1.keys
run zork1-status 0 empty -k z1.keys -S z1.scr zork1.z3
check "V3 status line location" \
    sh -c "python3 '$top/tests/screen.py' z1.scr 80 --row 0 | grep -q '^ West of House .*Score: 0  Moves: 1'"
check "V3 status line reverse" [ "$(cell z1.scr 0 5)" = 70 ]
check "V3 lower window text" \
    sh -c "python3 '$top/tests/screen.py' z1.scr | grep -q 'reveals a leaflet'"

# Photopia's colours, scene by scene, and the monochrome fallback.
# Photopia in screen mode: the walkthrough's first N commands as keys
# ("k" lines are single key presses), for the colour of each scene.
pkeys() {
    grep -v '^#' "$top/tests/walkthroughs/photopia.txt" | head -n "$1" |
        awk '{ if ($0 == "k") printf "k"; else printf "%s\n", $0 }'
}
# N:ATTRIBUTE pairs: the scene after N commands and its main attribute
# (real-world scenes are black on white; the story scenes coloured text)
photopia_scenes="10:04 28:01 40:70 52:0E 70:03 100:02"
# the attribute most cells have
main_attr() { python3 "$top/tests/screen.py" "$1" 80 --attrs | tr ' ' '\n' | sort | uniq -c | sort -rn | awk 'NR == 1 { print $2 }'; }
for sc in $photopia_scenes; do
    k=${sc%%:*} want=${sc#*:}
    pkeys "$k" > p$k.keys
    run photopia-$k 0 empty -s 1 -k p$k.keys -S p$k.scr photopia.z5
    check "photopia colour after $k commands: $want" [ "$(main_attr p$k.scr)" = "$want" ]
    run photopia-m$k 0 empty -m -s 1 -k p$k.keys -S pm$k.scr photopia.z5
    m=07                        # colours ignored: always white on black
    check "photopia monochrome after $k commands: $m" [ "$(main_attr pm$k.scr)" = "$m" ]
done

# ------------------------------------------------------------------
# Inform 6: selftest checks the code the compiler generates, as V3 and V5

if [ -f selftest.z3 ]; then
    echo "hello cube" > selftest.in
    for v in 3 5; do
        run selftest$v 0 selftest.in selftest.z$v
        has selftest$v "selftest: all passed"
        grep '^FAIL' selftest$v.out | sed 's/^/    /'
    done
fi

# ------------------------------------------------------------------
# save and restore

# undo history: gone after restart and after a restore from a file,
# kept after a restore that failed
printf 'r\nu\n' > undo-r.in
run undo-restart 0 undo-r.in undo5.z5
has undo-restart "restore_undo 0"
printf 's\nU1.SAV\nU1.SAV\n' > undo-s.in
run undo-restore 0 undo-s.in undo5.z5
has undo-restore "restored"
has undo-restore "restore_undo 0"
printf 's\nU2.SAV\nNONE.SAV\n' > undo-f.in
run undo-failed 0 undo-f.in undo5.z5
has undo-failed "restore failed"
has undo-failed "undo ok"

printf 'T1.SAV\nT1.SAV\n' > save5.in
run save5 0 save5.in save5.z5
has save5 "save result 1"
has save5 "restored g0 11 stack 77"
check "save5: Quetzal file" sh -c "head -c 12 T1.SAV | tail -c 4 | grep -q IFZS"
check "save5: no temporary file" sh -c "! ls | grep -q '^Z16[SB]'"

# Zork I: save, change the game, restore, and restore in a new session.
printf 'open mailbox\ntake leaflet\nsave\nZ1.SAV\nnorth\ndrop leaflet\nrestore\nZ1.SAV\ninventory\nlook\n' > zs1.in
run zork1-save 0 zs1.in -s 7 zork1.z3
has zork1-save "Ok."
has zork1-save "Ok."
check "zork1: restored inventory" sh -c "sed -n '/^>inventory/,/^>/p' zork1-save.out | grep -q leaflet"
check "zork1: restored room" sh -c "sed -n '/^>look/,\$p' zork1-save.out | grep -q 'West of House'"
printf 'restore\nZ1.SAV\ninventory\n' > zs2.in
run zork1-restore 0 zs2.in -s 7 zork1.z3
check "zork1: restore in a new session" sh -c "sed -n '/^>inventory/,/^>/p' zork1-restore.out | grep -q leaflet"

# Bad save files leave the game as it was.
head -c 60 Z1.SAV > TRUNC.SAV
printf 'not a save file at all, just text\n' > JUNK.SAV
cp Z1.SAV FLIP.SAV
printf '\377\377\377\377' | dd of=FLIP.SAV bs=1 seek=22 conv=notrunc 2>/dev/null
for bad in TRUNC JUNK FLIP T1 NOSUCH; do
    printf 'take leaflet\nrestore\n%s.SAV\ninventory\n' $bad > bad.in
    printf 'open mailbox\n' > bad0.in
    cat bad0.in bad.in > bad2.in
    run restore-$bad 0 bad2.in -s 7 zork1.z3
    has restore-$bad "[Restore failed:"
    check "restore-$bad: game unchanged" \
        sh -c "sed -n '/^>inventory/,\$p' restore-$bad.out | grep -q 'A leaflet'"
done
has restore-T1 "different story"
has restore-NOSUCH "cannot open"

# Broken containers and chunks (tests/quetzal.py): refused, the game as
# it was; an extra chunk, and the save uncompressed (UMem), restored.
for k in $(python3 "$top/tests/quetzal.py" kinds | cut -d' ' -f1) umem; do
    if [ $k = umem ]; then
        python3 "$top/tests/quetzal.py" umem zork1.z3 Z1.SAV Q.SAV
    else
        python3 "$top/tests/quetzal.py" bad $k Z1.SAV Q.SAV
    fi
    printf 'open mailbox\nrestore\nQ.SAV\ninventory\n' > q.in
    run q-$k 0 q.in -s 7 zork1.z3
    case $k in
    anno|umem)
        check "restore, $k: restored" sh -c "sed -n '/^>inventory/,\$p' q-$k.out | grep -q 'A leaflet'" ;;
    *)
        has q-$k "[Restore failed:"
        check "restore, $k: game unchanged" sh -c "sed -n '/^>inventory/,\$p' q-$k.out | grep -q 'empty-handed'" ;;
    esac
done

# Replacing a save never loses the old one: a full disk, a failed close,
# a failed rename (and its rollback) are injected (os_host.c), in a
# directory of their own so that leftover files show.
mkdir safe && cd safe || exit 2
cp ../Z1.SAV OLD.SAV
others() { ls | grep -v -e '^OLD\.SAV$' -e '^KEEP' -e '\.in$' -e '\.out$' -e '\.err$'; }
printf 'save\nKEEP.SAV\n' > keep.in
for f in WRITE_FAIL FAIL_CLOSE FAIL_RENAME=1 FAIL_RENAME=2; do
    cp OLD.SAV KEEP.SAV
    case $f in *=*) e="Z16_HOST_$f" ;; *) e="Z16_HOST_$f=1" ;; esac
    env "$e" "$z16" -s 7 ../zork1.z3 < keep.in > fail-$f.out 2> fail-$f.err
    check "save, $f: status 0" [ $? = 0 ]
    check "save, $f: reported" grep -q 'Save failed' fail-$f.out
    check "save, $f: old file kept" cmp -s OLD.SAV KEEP.SAV
    check "save, $f: nothing left over" [ -z "$(others)" ]
done
# the rollback fails too: both files kept, and named
cp OLD.SAV KEEP.SAV
Z16_HOST_FAIL_RENAME=2,3 "$z16" -s 7 ../zork1.z3 < keep.in > fail-both.out 2>&1
check "save, rollback failed: both named" grep -q 'old file is now Z16B0000.\$\$\$, the new one Z16S0000.\$\$\$' fail-both.out
check "save, rollback failed: old file kept" cmp -s OLD.SAV 'Z16B0000.$$$'
check "save, rollback failed: new file kept" sh -c "head -c 12 'Z16S0000.\$\$\$' | tail -c 4 | grep -q IFZS"
rm -f 'Z16B0000.$$$' 'Z16S0000.$$$' KEEP.SAV
# names in use are never overwritten: unrelated files with the
# temporary and backup names, and a save named like a temporary file
printf 'unrelated\n' > 'Z16S0000.$$$'
printf 'unrelated\n' > 'Z16B0000.$$$'
printf 'unrelated\n' > 'Z16SAVE.$$$'           # 0.01's fixed name
cp OLD.SAV KEEP.SAV
"$z16" -s 7 ../zork1.z3 < keep.in > clash.out 2>&1
check "save beside files of its temporary names: saved" sh -c "! cmp -s OLD.SAV KEEP.SAV && head -c 12 KEEP.SAV | tail -c 4 | grep -q IFZS"
check "save: unrelated files untouched" sh -c "grep -qx unrelated 'Z16S0000.\$\$\$' && grep -qx unrelated 'Z16B0000.\$\$\$' && grep -qx unrelated 'Z16SAVE.\$\$\$'"
check "save: nothing else left over" [ "$(others | wc -l)" = 3 ]
rm -f 'Z16S0000.$$$' 'Z16B0000.$$$' 'Z16SAVE.$$$' KEEP.SAV
printf 'save\nZ16S0000.$$$\nrestore\nZ16S0000.$$$\ninventory\n' > alias.in
printf 'open mailbox\ntake leaflet\n' | cat - alias.in > alias2.in
"$z16" -s 7 ../zork1.z3 < alias2.in > alias.out 2>&1
check "save named like its temporary file: restores" sh -c "sed -n '/^>inventory/,\$p' alias.out | grep -q leaflet"
check "save named like its temporary file: one file" [ "$(others)" = 'Z16S0000.$$$' ]
rm -f 'Z16S0000.$$$'
# a directory too long for the temporary name is refused, not truncated
long=$(printf 'd%.0s' $(seq 70))/X.SAV
printf 'save\n%s\n' "$long" > long.in
"$z16" -s 7 ../zork1.z3 < long.in > long.out 2>&1
check "save: too long a path refused" grep -q 'file name is too long' long.out
# auxiliary files (V5 save/restore with a table) go the same way
printf 'TEST.AUX\nTEST.AUX\n' > aux.in
"$z16" ../aux5.z5 < aux.in > aux.out 2>&1
check "aux save and restore" grep -q 'aux restore 8 ABCDEFGH' aux.out
cp TEST.AUX AUXOLD
for f in FAIL_CLOSE FAIL_RENAME=2; do
    case $f in *=*) e="Z16_HOST_$f" ;; *) e="Z16_HOST_$f=1" ;; esac
    env "$e" "$z16" ../aux5.z5 < aux.in > auxf.out 2>&1
    check "aux save, $f: failed" grep -q 'aux save 0' auxf.out
    check "aux save, $f: old file kept" cmp -s AUXOLD TEST.AUX
done
cd .. || exit 2

# Quetzal interoperability with frotz (dfrotz, its dumb interface):
# saves cross both ways, V3 and V5, and play resumes where it was.
# Skipped without dfrotz, unless Z16_INTEROP=1 (as in CI).
dfrotz=${DFROTZ:-dfrotz}
if command -v "$dfrotz" > /dev/null 2>&1; then
    # frotz: -L loads a save at startup; 2.55 adds ".qzl" to the name
    # typed for a save, 2.54 does not
    fsave() { ls "$1.qzl" "$1" 2>/dev/null | head -1; }
    frotz() { _n=$1; shift; timeout 60 "$dfrotz" -q -m -R "$work" "$@" > "$_n.out" 2> "$_n.err" < "$_n.in"; check "$_n: frotz exit status" [ $? = 0 ]; }

    printf 'open mailbox\ntake leaflet\nnorth\nsave\nZQ.SAV\n' > zq.in
    run zq-save 0 zq.in -s 1 zork1.z3
    printf 'inventory\nlook\n' > fq-load.in
    frotz fq-load -L ZQ.SAV zork1.z3
    has fq-load "A leaflet"
    has fq-load "north side of a white house"

    printf 'open mailbox\ntake leaflet\nnorth\nsave\nfq\n' > fq-save.in
    frotz fq-save -s 1 zork1.z3
    check "frotz wrote a V3 save" [ -n "$(fsave fq)" ]
    printf 'restore\n%s\ninventory\nlook\n' "$(fsave fq)" > zq-load.in
    run zq-load 0 zq-load.in zork1.z3
    has zq-load "A leaflet"
    has zq-load "north side of a white house"

    # Photopia: into the second scene, the red planet's ruins
    pcmds() { grep -v '^#' "$top/tests/walkthroughs/photopia.txt" | head -n 8; }
    { pcmds; printf 'save\nZP.SAV\n'; } > zp.in
    run zp-save 0 zp.in -s 1 photopia.z5
    printf 'look\n' > fp-load.in
    frotz fp-load -L ZP.SAV photopia.z5
    has fp-load "Scattered around you are the remains"

    { pcmds; printf 'save\nfp\n'; } > fp-save.in
    frotz fp-save -s 1 photopia.z5
    check "frotz wrote a V5 save" [ -n "$(fsave fp)" ]
    printf 'no\nk\nrestore\n%s\nlook\n' "$(fsave fp)" > zp-load.in
    run zp-load 0 zp-load.in photopia.z5
    has zp-load "Scattered around you are the remains"

    # a save three routines deep (tests/stories.py nest): frames,
    # locals, evaluation stacks and the save's branch (V3) or store (V5)
    # all carried across, both ways, compressed (CMem, what both write)
    # and uncompressed (UMem, which frotz cannot write: made by
    # tests/quetzal.py from z16's save, loaded by frotz)
    nest_ok() {   # NAME RESULT: the four lines the story prints
        check "$1: frame c" grep -q "c $2 555 32 31" $1.out    # after a prompt
        check "$1: frame b" grep -q '^b 333 444 7 21' $1.out
        check "$1: frame a" grep -q '^a 1000 222 8 12 11' $1.out
        check "$1: main" grep -q '^main 99' $1.out
    }
    for v in 3 5; do
        st=nest$v.z$v
        [ $v = 3 ] && r=R saved=R || r=2 saved=1
        printf 'NONE\nZN%s.SAV\n' $v > zn$v.in
        run zn$v-save 0 zn$v.in $st
        nest_ok zn$v-save $saved
        : > fn$v-load.in
        frotz fn$v-load -L ZN$v.SAV $st
        nest_ok fn$v-load $r
        python3 "$top/tests/quetzal.py" umem $st ZN$v.SAV ZU$v.SAV
        : > fu$v-load.in
        frotz fu$v-load -L ZU$v.SAV $st
        nest_ok fu$v-load $r
        printf 'none\nfn%s\n' $v > fn$v-save.in
        frotz fn$v-save $st
        nest_ok fn$v-save $saved
        printf '%s\n' "$(fsave fn$v)" > zn$v-load.in
        run zn$v-load 0 zn$v-load.in $st
        nest_ok zn$v-load $r
    done
elif [ "${Z16_INTEROP:-0}" = 1 ]; then
    not_ok "dfrotz not found (Z16_INTEROP=1)"
else
    echo "note: dfrotz not found, Quetzal interoperability not tested"
fi

# ------------------------------------------------------------------
# GRSAVE: a save directory per game (GRSAVE\GAME, GAME the name of the
# story file's directory), in a tree of its own:
#   gr/GAMES/ZORK123/ZORK1.Z3 ZORK2.Z3 ZORK3.Z3, gr/GAMES/AUXGAME/aux5.z5

mkdir -p gr/GAMES/ZORK123 gr/GAMES/AUXGAME gr/GAMES/OTHER && cd gr || exit 2
gr=$(pwd)
for i in 1 2 3; do cp ../zork$i.z3 GAMES/ZORK123/ZORK$i.Z3; done
cp ../aux5.z5 GAMES/AUXGAME/
sv=$gr/SAVES/ZORK123
grsave() { ls "$gr/SAVES/ZORK123" 2>/dev/null; }
# GRSAVE is given relative to the directory z16 runs in (../../SAVES
# from GAMES/ZORK123): the work directory's own path can be longer than
# DOS allows (TMPDIR in CI), and z16 rightly refuses too long a path.
# One absolute GRSAVE is tested below when it fits.
# gr NAME GRSAVE DIR STDIN-FILE Z16-ARGS...: run in DIR with GRSAVE
gr() {
    _n=$1 _g=$2 _d=$3 _i=$4
    shift 4
    (cd "$_d" && GRSAVE=$_g timeout 120 "$z16" "$@") < "$_i" > "$_n.out" 2> "$_n.err"
    check "$_n: status 0" [ $? = 0 ]
}
inv_leaflet() { sed -n '/^>inventory/,$p' "$1.out" | grep -q 'A leaflet'; }
printf 'open mailbox\ntake leaflet\nsave\n\n' > grs1.in
printf 'restore\n\ninventory\n' > grr1.in

# unset and empty: saves go where they always did, beside the story
(unset GRSAVE; cd GAMES/ZORK123 && "$z16" -s 7 ZORK1.Z3) < grs1.in > gr-unset.out 2>&1
check "GRSAVE unset: saved beside the story" [ -f GAMES/ZORK123/ZORK1.SAV ]
check "GRSAVE unset: offered the plain name" grep -qF 'Save to file [ZORK1.SAV]' gr-unset.out
rm -f GAMES/ZORK123/ZORK1.SAV
gr gr-empty "" GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
check "GRSAVE empty: saved beside the story" [ -f GAMES/ZORK123/ZORK1.SAV ]
gr gr-blank "   " GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
check "GRSAVE blank: no directory made" [ ! -d SAVES ] && [ ! -d GAMES/ZORK123/SAVES ]
rm -f GAMES/ZORK123/ZORK1.SAV

# the three Zork games, launched from within their directory with
# GRSAVE missing: the directories are made, each game has its own save
gr gr-z1 ../../SAVES GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
check "GRSAVE: offered GRSAVE/GAME/STORY.SAV" grep -qF "Save to file [../../SAVES/ZORK123/ZORK1.SAV]" gr-z1.out
check "GRSAVE: Zork I saved" sh -c "head -c 12 '$sv/ZORK1.SAV' | tail -c 4 | grep -q IFZS"
check "GRSAVE: not beside the story" [ ! -f GAMES/ZORK123/ZORK1.SAV ]
printf 'save\n\n' > grs.in
gr gr-z2 ../../SAVES GAMES/ZORK123 grs.in -s 7 ZORK2.Z3
gr gr-z3 ../../SAVES GAMES/ZORK123 grs.in -s 7 ZORK3.Z3
check "GRSAVE: three games, three saves in one directory" \
    [ "$(grsave | tr '\n' ' ')" = "ZORK1.SAV ZORK2.SAV ZORK3.SAV " ]
for i in 1 2 3; do
    printf 'restore\n\n' > grr.in
    gr gr-r$i ../../SAVES GAMES/ZORK123 grr.in -s 7 ZORK$i.Z3
    check "GRSAVE: Zork $i restores its own save" sh -c "grep -q 'Ok\.' gr-r$i.out && ! grep -q 'Restore failed' gr-r$i.out"
done
gr gr-r1 ../../SAVES GAMES/ZORK123 grr1.in -s 7 ZORK1.Z3
check "GRSAVE: Zork I restored" inv_leaflet gr-r1
# the directory exists now: the save is replaced, nothing left over
gr gr-again ../../SAVES/ GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
check "GRSAVE with a trailing separator: same directory" grep -qF "[../../SAVES/ZORK123/ZORK1.SAV]" gr-again.out
check "GRSAVE: replaced, nothing left over" \
    [ "$(grsave | tr '\n' ' ')" = "ZORK1.SAV ZORK2.SAV ZORK3.SAV " ]

# the game's directory comes from the story's path, however it is given
gr gr-root ../SAVES GAMES grr1.in -s 7 ZORK123/ZORK1.Z3
check "GRSAVE: launched from the games root" inv_leaflet gr-root
gr gr-up ../../SAVES GAMES/OTHER grr1.in -s 7 ../ZORK123/./ZORK1.Z3
check "GRSAVE: a path with .. and ." inv_leaflet gr-up
gr gr-abs " ../../SAVES " GAMES/OTHER grr1.in -s 7 "$gr/GAMES/ZORK123/ZORK1.Z3"
check "GRSAVE: an absolute story path, GRSAVE with spaces" inv_leaflet gr-abs
# the whole games root moved: the same save directory
mkdir MOVED && cp -R GAMES MOVED/
gr gr-moved ../../../SAVES MOVED/GAMES/ZORK123 grr1.in -s 7 ZORK1.Z3
check "GRSAVE: games root moved" inv_leaflet gr-moved
# names as DOS keeps them: upper case, cut to 8.3
mkdir GAMES/longdirname.text && cp GAMES/ZORK123/ZORK1.Z3 GAMES/longdirname.text/
gr gr-83 ../../SAVES GAMES/longdirname.text grs1.in -s 7 ZORK1.Z3
check "GRSAVE: directory named as in DOS" [ -f SAVES/LONGDIRN.TEX/ZORK1.SAV ]

# a bare name typed goes to the save directory; a path is used as typed
printf 'open mailbox\ntake leaflet\nsave\nMINE.SAV\nsave\n../../EXPL.SAV\nsave\n./HERE.SAV\n' > grx.in
gr gr-names ../../SAVES GAMES/ZORK123 grx.in -s 7 ZORK1.Z3
check "GRSAVE: bare name in the save directory" [ -f "$sv/MINE.SAV" ]
check "GRSAVE: a path as typed" [ -f EXPL.SAV ]
check "GRSAVE: relative path as typed" [ -f GAMES/ZORK123/HERE.SAV ]
rm -f GAMES/ZORK123/HERE.SAV
printf 'restore\n../../EXPL.SAV\ninventory\n' > grx2.in
gr gr-expl ../../SAVES GAMES/ZORK123 grx2.in -s 7 ZORK1.Z3
check "GRSAVE: restore from a path as typed" inv_leaflet gr-expl
printf 'restore\nMINE.SAV\ninventory\n' > grx3.in
gr gr-mine ../../SAVES GAMES/ZORK123 grx3.in -s 7 ZORK1.Z3
check "GRSAVE: restore of a bare name" inv_leaflet gr-mine

# a restore never makes directories; a save that cannot make them
# fails and says so, with nothing written anywhere else
gr gr-nodir ../../NOSAVES GAMES/ZORK123 grr1.in -s 7 ZORK1.Z3
check "GRSAVE: restore from a missing directory" grep -q 'Restore failed: cannot open' gr-nodir.out
check "GRSAVE: restore makes no directory" [ ! -d NOSAVES ]
printf 'a file\n' > BLOCK
gr gr-block ../../BLOCK/SAVES GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
check "GRSAVE: cannot create, reported" grep -qF "cannot create the directory ../../BLOCK." gr-block.out
check "GRSAVE: cannot create, no save elsewhere" sh -c "! ls GAMES/ZORK123 | grep -qv '\.Z3\$'"
mkdir SAVES2 && printf 'a file\n' > SAVES2/ZORK123
gr gr-block2 ../../SAVES2 GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
check "GRSAVE: game directory cannot be made" grep -qF "cannot create the directory ../../SAVES2/ZORK123." gr-block2.out
cp "$sv/ZORK1.SAV" OLD.SAV
(cd GAMES/ZORK123 && GRSAVE=../../SAVES Z16_HOST_WRITE_FAIL=1 "$z16" -s 7 ZORK1.Z3) < grs1.in > gr-wfail.out 2>&1
check "GRSAVE: write failure reported" grep -q 'Save failed: disk full' gr-wfail.out
check "GRSAVE: write failure, old save kept" cmp -s OLD.SAV "$sv/ZORK1.SAV"
check "GRSAVE: write failure, nothing left over" \
    [ "$(grsave | tr '\n' ' ')" = "MINE.SAV ZORK1.SAV ZORK2.SAV ZORK3.SAV " ]
long=$(printf 'd%.0s' $(seq 70))
gr gr-long "$long" GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
check "GRSAVE too long: refused" grep -q 'GRSAVE directory name is too long' gr-long.out

# the exact room for a path (NAME_MAX_LEN, 80 with the zero): GRSAVE,
# a separator unless it ends in one or a colon, ZORK123, a separator,
# an 8.3 name.  From GAMES/ZORK123, GRSAVE ../../LLL...: 59 characters
# with the separator added, 60 too many
grlen() { printf '../../%s%s' "$(printf 'L%.0s' $(seq $(($1 - 6 - ${#2}))))" "$2"; }
for t in 58,,fit 59,,long 59,/,fit 60,/,long 59,:,fit 60,:,long; do
    len=${t%%,*} rest=${t#*,} end=${rest%%,*} want=${rest#*,}
    g=$(grlen $len "$end")
    case $end in /) o=gr-len$len-sep ;; :) o=gr-len$len-colon ;; *) o=gr-len$len ;; esac
    gr $o "$g" GAMES/ZORK123 grs1.in -s 7 ZORK1.Z3
    case $end in
    /|:) d=${g}ZORK123 ;;
    *)   d=$g/ZORK123 ;;
    esac
    if [ $want = fit ]; then
        check "GRSAVE of $len ('$end'): fits" [ -f "GAMES/ZORK123/$d/ZORK1.SAV" ]
    else
        check "GRSAVE of $len ('$end'): too long" grep -q 'GRSAVE directory name is too long' $o.out
    fi
done
rm -rf "$gr"/LLL*

# the story's directory cannot be found (here the current directory is
# too long for z16): GRSAVE is not dropped for the story's disk; bare
# and default names are refused, a path is used as typed
deep=GAMES/DEEP$(printf '/dddddddd%.0s' $(seq 20))
mkdir -p "$deep" && cp GAMES/ZORK123/ZORK1.Z3 "$deep/"
printf 'open mailbox\ntake leaflet\nsave\n\nsave\nMINE.SAV\nrestore\n\nsave\n./HERE.SAV\n' > grf.in
gr gr-fail ../SAVES "$deep" grf.in -s 7 ZORK1.Z3
check "GRSAVE, directory not found: refused, said" \
    [ "$(grep -c "GRSAVE: cannot find the story's directory" gr-fail.out)" = 3 ]
check "GRSAVE, directory not found: nothing saved by default" \
    [ "$(ls "$deep")" = "HERE.SAV
ZORK1.Z3" ]
(unset GRSAVE; cd "$deep" && "$z16" -s 7 ZORK1.Z3) < grs1.in > gr-fail0.out 2>&1
check "GRSAVE unset, same directory: saves as before" [ -f "$deep/ZORK1.SAV" ]
rm -rf GAMES/DEEP

# an absolute GRSAVE, when the work directory's path leaves room
if [ $(( ${#gr} + 1 + 6 + 8 + 13 )) -lt 80 ]; then
    gr gr-absg "$gr/SAVES" GAMES/OTHER grr1.in -s 7 ../ZORK123/ZORK1.Z3
    check "GRSAVE: absolute, offered in full" grep -qF "Restore from file [$sv/ZORK1.SAV]" gr-absg.out
    check "GRSAVE: absolute, restored" inv_leaflet gr-absg
else
    echo "note: work directory path too long for an absolute GRSAVE, not tested"
fi

# auxiliary files too
printf 'TEST.AUX\nTEST.AUX\n' > graux.in
gr gr-aux ../../SAVES GAMES/AUXGAME graux.in aux5.z5
check "GRSAVE: aux save and restore" grep -q 'aux restore 8 ABCDEFGH' gr-aux.out
check "GRSAVE: aux file in the save directory" [ -f SAVES/AUXGAME/TEST.AUX ]
cd .. || exit 2

# ------------------------------------------------------------------
# memory: low conventional memory, cache sizes

Z16_HOST_FARMAX=8000 run lowmem 2 empty photopia.z5
has lowmem "not enough memory"
Z16_HOST_FARMAX=24000 run smallmem 0 empty -u 0 photopia.z5
has smallmem "instructions"

# ------------------------------------------------------------------
# complete games (tests/walkthroughs): the end must be reached, and
# with the smallest cache the transcript must be identical

for w in "$top"/tests/walkthroughs/*.txt; do
    [ -f "$w" ] || continue
    name=$(basename "$w" .txt)
    story=$(ls "$name".z? 2>/dev/null | head -1)
    # an Inform 6 story not built is skipped (noted above)
    [ -z "$story" ] && [ -f "$top/tests/inform/$name.inf" ] && continue
    [ -n "$story" ] || { not_ok "$name: no story"; continue; }
    seed=$(sed -n 's/^# seed: *//p' "$w")
    grep -v '^#' "$w" > "$name.in"
    run walk-$name 0 "$name.in" -s "${seed:-1}" "$story"
    sed -n 's/^# expect: *//p' "$w" | while IFS= read -r phrase; do
        if grep -qF -- "$phrase" "walk-$name.out"; then
            echo ok
        else
            echo "FAIL: walk-$name: no '$phrase'"
        fi
    done > "walk-$name.chk"
    pass=$((pass + $(grep -c '^ok' "walk-$name.chk")))
    nf=$(grep -c '^FAIL' "walk-$name.chk")
    [ "$nf" -gt 0 ] && grep '^FAIL' "walk-$name.chk"
    fail=$((fail + nf))
    run walk-$name-c0 0 "$name.in" -c 0 -s "${seed:-1}" "$story"
    check "walk-$name: same with the smallest cache" \
        cmp -s "walk-$name.out" "walk-$name-c0.out"
done

# ------------------------------------------------------------------

echo "$pass passed, $fail failed"
if [ "$fail" -ne 0 ] || [ "${KEEP:-0}" = 1 ]; then
    echo "work directory: $work"
else
    rm -rf "$work"
fi
[ "$fail" -eq 0 ]
