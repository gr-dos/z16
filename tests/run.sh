#!/bin/sh
#
# Test z16.exe under DOSBox-X.
#
# Batch files run every DOS-side step, and the results are checked on
# the host afterwards.  Step N records z16's exit status in RN.TXT and
# its standard output in ON.TXT; steps are named here and numbered as
# they are added.  DOS cannot redirect standard error, so diagnostics
# are only checked by tests/host.sh.  rc.bat uses goto rather than "if
# errorlevel N echo ... >file" because the DOSBox-X shell opens the
# redirection even when the test is false.
#
# DOSBox-X runs as an 8086 ("cputype=8086"), so an instruction newer
# than the 8086 is an invalid-opcode crash and a failed step: first as
# a CGA machine (colour), then as a Hercules machine (monochrome
# adapter, video memory at B000h).
#
# Needs python3 (tests/stories.py, tests/screen.py) and the fixtures of
# scripts/fetch-fixtures.
#
# Usage: tests/run.sh [path/to/z16.exe]
# Environment: DOSBOX (default dosbox-x), KEEP=1 to keep the work
#              directory, Z16_FIXTURES (default build/fixtures),
#              Z16_WALK=0 to skip the complete games.

set -u

top=$(cd "$(dirname "$0")/.." && pwd)
exe=${1:-$top/z16.exe}
fx=${Z16_FIXTURES:-$top/build/fixtures}
DOSBOX=${DOSBOX:-dosbox-x}

command -v "$DOSBOX" >/dev/null || { echo "$DOSBOX not found" >&2; exit 2; }
[ -f "$exe" ] || { echo "$exe not found" >&2; exit 2; }
[ -f "$fx/zork1.z3" ] || { echo "fixtures missing: run scripts/fetch-fixtures" >&2; exit 2; }
exe=$(cd "$(dirname "$exe")" && pwd)/$(basename "$exe")

work=$(mktemp -d "${TMPDIR:-/tmp}/dosz16.XXXXXX")
pass=0
fail=0
LC_ALL=C
export LC_ALL

# ------------------------------------------------------------------
# fixtures

cd "$work" || exit 2
cp "$exe" z16.exe
cp "$top/build/eat.exe" eat.exe || exit 2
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

cat > rc.bat <<'EOS'
@echo off
if errorlevel 4 goto rc4
if errorlevel 3 goto rc3
if errorlevel 2 goto rc2
if errorlevel 1 goto rc1
echo rc0 >c:\r%1.txt
goto end
:rc1
echo rc1 >c:\r%1.txt
goto end
:rc2
echo rc2 >c:\r%1.txt
goto end
:rc3
echo rc3 >c:\r%1.txt
goto end
:rc4
echo rc4 >c:\r%1.txt
:end
EOS

: > empty.txt
n=0
batch=cga.bat
printf '@echo off\r\n' > cga.bat
printf '@echo off\r\n' > herc.bat

# step NAME COMMAND...: a DOS step in the current batch file (its
# output in C:\, whatever the current directory)
step() {
    n=$((n + 1))
    eval "step_$1=$n"
    shift
    printf '%s >c:\\o%d.txt\r\ncall c:\\rc %d\r\n' "$*" "$n" "$n" >> "$batch"
}

# dos COMMAND...: a plain command in the current batch file
dos() {
    printf '%s\r\n' "$*" >> "$batch"
}

# ---- command line ----
step help z16 --help
step help_h z16 -h
step help_q z16 -?
step version z16 --version
step badopt z16 --bogus
step nostory z16
step twostor z16 a.z3 b.z3
step badnum z16 -c x hello5.z5

# ---- stories that cannot be loaded ----
step missing z16 nosuch.z5
step empty z16 empty.z5
step trunc z16 trunc.z5
step ver6 z16 ver6.z5
step ver4 z16 ver4.z5
step badstat z16 badstat.z5

# ---- diagnostic stories ----
step hello3 z16 hello3.z3 '<empty.txt'
step hello5 z16 hello5.z5 '<empty.txt'
step recurse z16 recurse.z5 '<empty.txt'
step deep z16 deep.z5 '<empty.txt'
step stackov z16 stackov.z5 '<empty.txt'
step underflw z16 underflw.z5 '<empty.txt'
step illegal3 z16 illegal3.z3 '<empty.txt'
step badwrite z16 badwrite.z5 '<empty.txt'
step divzero z16 divzero.z5 '<empty.txt'
step pastend3 z16 pastend3.z3 '<empty.txt'
step pastpg3 z16 pastpg3.z3 '<empty.txt'
for c in o n r t e; do
    printf '%s\r\nhello world\r\n' "$c" > wrap$c.in
    step wrap$c z16 wrap5.z5 "<wrap$c.in"
done
step rbend5 z16 rbend5.z5 '<empty.txt'
step rwend5 z16 rwend5.z5 '<empty.txt'
step arith z16 arith.z5 '<empty.txt'
step objects3 z16 objects3.z3 '<empty.txt'
step objects5 z16 objects5.z5 '<empty.txt'
step tables z16 tables.z5 '<empty.txt'
printf '\r\n\r\n\r\n' > enter3.txt
printf '\n\n\n' > enter3.key
step preload z16 preload.z5 '<enter3.txt'
step preloads z16 -k enter3.key -S preload.scr preload.z5
step big5 z16 big5.z5 '<empty.txt'
step big5c0 z16 -c 0 big5.z5 '<empty.txt'
step big3c0 z16 -c 0 big3.z3 '<empty.txt'

# ---- third-party test suites ----
echo all > all.txt
step czech z16 czech.z5 '<empty.txt'
step praxix z16 -u 2 praxix.z5 '<all.txt'
if [ -f selftest.z3 ]; then
    printf 'hello cube\r\n' > hello.txt
    step selftest3 z16 selftest.z3 '<hello.txt'
    step selftest5 z16 selftest.z5 '<hello.txt'
fi

# ---- screen mode (CGA colour) ----
printf 'a\033\110\nhello world\nfoo\033\073\001\001' > input.key
printf 'x' > any.key
printf 'open mailbox\n' > zork.key
step input z16 -k input.key -S input.scr input.z5
step windows z16 -k any.key -S win.scr windows.z5
step winmono z16 -m -k any.key -S winm.scr windows.z5
step zorkscr z16 -k zork.key -S zork.scr zork1.z3

# ---- Photopia's colours ----
# Photopia in screen mode: the walkthrough's first N commands as keys
# ("k" lines are single key presses), for the colour of each scene.
pkeys() {
    grep -v '^#' "$top/tests/walkthroughs/photopia.txt" | head -n "$1" |
        awk '{ if ($0 == "k") printf "k"; else printf "%s\n", $0 }'
}
# N:ATTRIBUTE pairs: the scene after N commands and its main attribute
# (real-world scenes are black on white; the story scenes coloured text)
photopia_scenes="10:04 28:01 40:70 52:0E 70:03 100:02"
for sc in $photopia_scenes; do
    k=${sc%%:*}
    pkeys "$k" > p$k.key
    step "p$k" z16 -s 1 -k p$k.key -S p$k.scr photopia.z5
done

# ---- save and restore ----
printf 'T1.SAV\nT1.SAV\n' > save5.in
printf 'open mailbox\ntake leaflet\nsave\nZ1.SAV\nnorth\ndrop leaflet\nrestore\nZ1.SAV\ninventory\nlook\n' > zs1.in
printf 'restore\nZ1.SAV\ninventory\n' > zs2.in
printf 'open mailbox\ntake leaflet\nrestore\nJUNK.SAV\ninventory\n' > zs3.in
printf 'open mailbox\ntake leaflet\nrestore\nT1.SAV\ninventory\n' > zs4.in
printf 'not a save file at all, just text\r\n' > JUNK.SAV
step save5 z16 save5.z5 '<save5.in'
printf 'r\r\nu\r\n' > undor.in
printf 's\r\nU1.SAV\r\nU1.SAV\r\n' > undos.in
printf 's\r\nU2.SAV\r\nNONE.SAV\r\n' > undof.in
step undor z16 undo5.z5 '<undor.in'
step undos z16 undo5.z5 '<undos.in'
step undof z16 undo5.z5 '<undof.in'
step zsave z16 -s 7 zork1.z3 '<zs1.in'
step zrestore z16 -s 7 zork1.z3 '<zs2.in'
step zjunk z16 -s 7 zork1.z3 '<zs3.in'
step zforeign z16 -s 7 zork1.z3 '<zs4.in'
# replacing a save: beside unrelated files with the old fixed temporary
# name and the first temporary and backup names, none overwritten; a
# name DOS truncates to a temporary name (Z16S00011 is Z16S0001)
for f in 'Z16SAVE.$$$' 'Z16S0000.$$$' 'Z16B0000.$$$'; do
    printf 'unrelated\r\n' > "$f"
done
printf 'open mailbox\r\ntake leaflet\r\nnorth\r\nsave\r\nZ1.SAV\r\n' > zs5.in
printf 'restore\r\nZ1.SAV\r\nlook\r\n' > zs6.in
printf 'open mailbox\r\ntake leaflet\r\nsave\r\nZ16S00011.$$$\r\n' > zs7.in
printf 'restore\r\nZ16S0001.$$$\r\ninventory\r\n' > zs8.in
step zresave z16 -s 7 zork1.z3 '<zs5.in'
step zrerest z16 -s 7 zork1.z3 '<zs6.in'
step zalias z16 -s 7 zork1.z3 '<zs7.in'
step zalias2 z16 -s 7 zork1.z3 '<zs8.in'

# ---- low conventional memory (eat KB: leave only KB KiB free) ----
printf 'no\r\n\r\nz\r\n' > p.in
step lowmem eat 60 z16.exe photopia.z5 '<p.in'
step lowcache eat 100 z16.exe -v photopia.z5 '<p.in'
step minmem eat 74 z16.exe -v -u 0 -c 0 photopia.z5 '<p.in'

# ---- complete games, in stream mode ----
walks=
if [ "${Z16_WALK:-1}" != 0 ]; then
    for w in "$top"/tests/walkthroughs/*.txt; do
        [ -f "$w" ] || continue
        name=$(basename "$w" .txt)
        story=$(ls "$name".z? 2>/dev/null | head -1)
        [ -n "$story" ] || continue
        seed=$(sed -n 's/^# seed: *//p' "$w")
        grep -v '^#' "$w" | sed 's/$/\r/' > "$name.in"
        step "w_$name" z16 -s "${seed:-1}" -v "$story" "<$name.in"
        walks="$walks $name"
    done
fi

# ---- GRSAVE: a save directory per game ----
# C:\GAMES\ZORK123\ZORK1.Z3, ZORK2.Z3, ZORK3.Z3, and a copy of the games
# root moved to C:\MOVED\GAMES; C:\SAVES is made by the first save.
# A second drive, D: (the D directory), holds D:\DGAMES\ZORKD\ZORK1.Z3
# and gets D:\SAVES, as on a GR-DOS CF card (story on C:, saves on D:).
# No step saves beside the stories in C:\GAMES with GRSAVE set, so
# nothing may appear there.
mkdir -p GAMES/ZORK123 GAMES/OTHER MOVED/GAMES/ZORK123 D/DGAMES/ZORKD
cp zork1.z3 D/DGAMES/ZORKD/ZORK1.Z3
for i in 1 2 3; do cp zork$i.z3 GAMES/ZORK123/ZORK$i.Z3; done
cp zork1.z3 MOVED/GAMES/ZORK123/ZORK1.Z3
printf 'a file\r\n' > BLOCK
printf 'open mailbox\r\ntake leaflet\r\nsave\r\n\r\n' > gs1.in
printf 'save\r\n\r\n' > gs.in
printf 'restore\r\n\r\n' > gr.in
printf 'restore\r\n\r\ninventory\r\n' > gr1.in
printf 'open mailbox\r\ntake leaflet\r\nsave\r\nMINE.SAV\r\nsave\r\nC:\\EXPL.SAV\r\n' > gnames.in
printf 'restore\r\nMINE.SAV\r\ninventory\r\n' > gmine.in
printf 'open mailbox\r\ntake leaflet\r\nsave\r\nGROOT.SAV\r\n' > groot.in
printf 'open mailbox\r\ntake leaflet\r\nsave\r\n\r\nsave\r\nQTEST.SAV\r\n' > gq.in
dos 'set GRSAVE=C:\SAVES'
dos 'cd \GAMES\ZORK123'
step gz1 'c:\z16' -s 7 ZORK1.Z3 '<c:\gs1.in'
step gz2 'c:\z16' -s 7 ZORK2.Z3 '<c:\gs.in'
step gz3 'c:\z16' -s 7 ZORK3.Z3 '<c:\gs.in'
step gr2 'c:\z16' -s 7 ZORK2.Z3 '<c:\gr.in'
step gr3 'c:\z16' -s 7 ZORK3.Z3 '<c:\gr.in'
step gr1 'c:\z16' -s 7 ZORK1.Z3 '<c:\gr1.in'
step gdrive 'c:\z16' -s 7 C:ZORK1.Z3 '<c:\gr1.in'
step gnames 'c:\z16' -s 7 ZORK1.Z3 '<c:\gnames.in'
step gmine 'c:\z16' -s 7 ZORK1.Z3 '<c:\gmine.in'
dos 'cd \GAMES'
step groot 'c:\z16' -s 7 'ZORK123\ZORK1.Z3' '<c:\gr1.in'
dos 'cd \GAMES\OTHER'
step gup 'c:\z16' -s 7 '..\ZORK123\ZORK1.Z3' '<c:\gr1.in'
dos 'cd \MOVED\GAMES\ZORK123'
step gmoved 'c:\z16' -s 7 ZORK1.Z3 '<c:\gr1.in'
dos 'cd \'
step gabs 'c:\z16' -s 7 'c:\games\zork123\zork1.z3' '<c:\gr1.in'
dos 'set GRSAVE=D:\SAVES'
dos 'cd \GAMES\ZORK123'
step gdsave 'c:\z16' -s 7 ZORK1.Z3 '<c:\gs1.in'
step gdrest 'c:\z16' -s 7 ZORK1.Z3 '<c:\gr1.in'
dos 'd:'
dos 'cd \DGAMES\ZORKD'
dos 'c:'
dos 'cd \GAMES\OTHER'
step gdrel 'c:\z16' -s 7 D:ZORK1.Z3 '<c:\gs1.in'
step gdrelr 'c:\z16' -s 7 D:ZORK1.Z3 '<c:\gr1.in'
dos 'd:'
dos 'cd \'
dos 'c:'
dos 'set GRSAVE=Q:\SAVES'
dos 'cd \GAMES\ZORK123'
step gqdrive 'c:\z16' -s 7 ZORK1.Z3 '<c:\gq.in'
dos 'set GRSAVE=C:\BLOCK\SAVES'
dos 'cd \GAMES\ZORK123'
step gblock 'c:\z16' -s 7 ZORK1.Z3 '<c:\gs1.in'
dos 'set GRSAVE=C:\NOSAVES'
step gnodir 'c:\z16' -s 7 ZORK1.Z3 '<c:\gr1.in'
dos 'set GRSAVE='
dos 'cd \MOVED\GAMES\ZORK123'
step gunset 'c:\z16' -s 7 ZORK1.Z3 '<c:\gs1.in'
dos 'cd \'
dos 'set GRSAVE=C:\SAVES'
step gdriveroot 'c:\z16' -s 7 zork1.z3 '<c:\groot.in'
dos 'set GRSAVE='

# ---- monochrome adapter (Hercules) ----
batch=herc.bat
step hwin z16 -k any.key -S hwin.scr windows.z5
step hzork z16 -k zork.key -S hzork.scr zork1.z3
for sc in $photopia_scenes; do
    k=${sc%%:*}
    step "hp$k" z16 -s 1 -k p$k.key -S hp$k.scr photopia.z5
done

# Quetzal interoperability of the DOS build with frotz (dfrotz), when
# it is there: z16 saves three routines deep (tests/stories.py nest) in
# the CGA batch, frotz loads those saves and writes its own between the
# batches, and z16 restores frotz's in the Hercules batch
dfrotz=${DFROTZ:-dfrotz}
command -v "$dfrotz" > /dev/null 2>&1 && interop=1 || interop=0
if [ $interop = 0 ] && [ "${Z16_INTEROP:-0}" = 1 ]; then
    echo "dfrotz not found (Z16_INTEROP=1)" >&2
    exit 2
fi
if [ $interop = 1 ]; then
    batch=cga.bat
    for v in 3 5; do
        printf 'NONE\r\nDN%s.SAV\r\n' $v > dn$v.in
        printf 'FN%s.SAV\r\n' $v > dl$v.in
        step "dn${v}_save" z16 nest$v.z$v "<dn$v.in"
    done
    batch=herc.bat
    for v in 3 5; do
        step "dn${v}_load" z16 nest$v.z$v "<dl$v.in"
    done
fi

# broken save files (tests/quetzal.py), made from the CGA batch's
# Z1.SAV between the batches: each refused, the game as it was; and the
# same save with an extra chunk, and uncompressed (UMem), restored
qkinds=$(python3 "$top/tests/quetzal.py" kinds | cut -d' ' -f1)
qn=0
for k in $qkinds umem; do
    qn=$((qn + 1))
    printf 'open mailbox\r\nrestore\r\nQ%02d.SAV\r\ninventory\r\n' $qn > q$qn.in
    step "q_$(echo $k | tr - _)" z16 -s 7 zork1.z3 "<q$qn.in"
done

# dosbox MACHINE STEPS-FILE: run a batch file in an emulated 8086
dosbox() {
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 1800 \
        "$DOSBOX" -defaultconf -silent -nogui -nomenu \
        -set "dosbox machine=$1" -set "cpu cputype=8086" \
        -set "cpu core=normal" -set "cpu cycles=max" \
        -c "mount c \"$work\"" -c "mount d \"$work/D\"" -c "c:" \
        -c "$2" -c "exit" >>dosbox.log 2>&1
}

dosbox cga cga.bat
if [ $interop = 1 ]; then
    for v in 3 5; do
        timeout 60 "$dfrotz" -q -m -R "$work" -L DN$v.SAV nest$v.z$v \
            < /dev/null > fl$v.out 2>&1
        # frotz 2.55 adds .qzl to the name typed, 2.54 does not
        printf 'none\nfn%s.sav\n' $v | timeout 60 "$dfrotz" -q -m -R "$work" \
            nest$v.z$v > fs$v.out 2>&1
        f=$(ls fn$v.sav.qzl fn$v.sav 2>/dev/null | head -1)
        [ -n "$f" ] && mv "$f" FN$v.SAV
    done
fi
qn=0
for k in $qkinds; do
    qn=$((qn + 1))
    python3 "$top/tests/quetzal.py" bad $k Z1.SAV "$(printf 'Q%02d.SAV' $qn)"
done
python3 "$top/tests/quetzal.py" umem zork1.z3 Z1.SAV "$(printf 'Q%02d.SAV' $((qn + 1)))"
dosbox hercules herc.bat

# ------------------------------------------------------------------
# checks

ok()     { pass=$((pass + 1)); }
not_ok() { echo "FAIL: $*"; fail=$((fail + 1)); }

num() { eval "echo \$step_$1"; }
out() { echo "O$(num "$1").TXT"; }

# check NAME COMMAND...
check() {
    name=$1
    shift
    if "$@"; then ok; else not_ok "$name"; fi
}

# rc NAME EXPECTED-STATUS
rc() {
    sn=$(num "$1")
    got=$(tr -d ' \r' < "R$sn.TXT" 2>/dev/null | sed 's/^rc//')
    if [ "$got" = "$2" ]; then
        ok
    else
        not_ok "$1 (step $sn): exit status ${got:-missing}, expected $2"
    fi
}

# has NAME TEXT: the step's output contains TEXT
has() {
    if tr -d '\r' < "$(out "$1")" 2>/dev/null | grep -qF -- "$2"; then
        ok
    else
        not_ok "$1: no '$2'"
    fi
}

# expect NAME < expected-lines; compares the output, trailing spaces and
# CRs removed
expect() {
    tr -d '\r' < "$(out "$1")" 2>/dev/null | sed 's/ *$//' > got.txt
    sed 's/ *$//' > want.txt
    if cmp -s got.txt want.txt; then
        ok
    else
        not_ok "$1: output differs"
        diff want.txt got.txt | head -20 | sed 's/^/    /'
    fi
}

scr()  { python3 "$top/tests/screen.py" "$@"; }
cell() { scr "$1" 80 --cell "$2" "$3"; }
row()  { scr "$1" 80 --row "$2"; }

# command line
rc help 0
has help "Usage: z16"
rc help_h 0
check "-h same as --help" cmp -s "$(out help)" "$(out help_h)"
rc help_q 0
check "-? same as --help" cmp -s "$(out help)" "$(out help_q)"
rc version 0
expect version <<EOS
z16 (dos-z16) $(cat "$top/VERSION")
EOS
rc badopt 1
expect badopt < /dev/null
rc nostory 1
rc twostor 1
rc badnum 1

# stories that cannot be loaded
for s in missing empty trunc ver6 ver4 badstat; do
    rc $s 2
done

# diagnostic stories
rc hello3 0
expect hello3 <<'EOS'
Hello from a V3 story.
EOS
rc hello5 0
expect hello5 <<'EOS'
Hello from a V5 story.
EOS
rc recurse 0
expect recurse <<'EOS'
100
EOS
for s in deep stackov underflw illegal3 badwrite divzero; do
    rc $s 3
done
for s in pastend3 pastpg3 rbend5 rwend5 wrapo wrapn wrapr wrapt wrape; do
    rc $s 3                             # the messages: host.sh
    check "$s: stopped before going on" sh -c "! grep -q survived $(out $s)"
done
has illegal3 "before"
rc arith 0
expect arith <<'EOS'
-32768 0
-32768 0
-16384 0
-3 1
-3 -1
3 -1
-32767 0
EOS
rc objects3 0
expect objects3 <<'EOS'
box 1 3 0
5 7 0 4 4 3 0
999 3 2 0 0
EOS
rc objects5 0
check "objects5 same as objects3" cmp -s "$(out objects3)" "$(out objects5)"
rc tables 0
expect tables <<'EOS'
4
ABCD
EFGH
8
EOS
rc preload 0
has preload "len 200 last r"
has preload "len 201 last s"
has preload "len 255 last u"
rc preloads 0
python3 "$top/tests/screen.py" PRELOAD.SCR > preload.txt
check "preload in screen mode: all three reads" grep -q 'preload done' preload.txt
for s in big5 big5c0 big3c0; do
    rc $s 0
    has $s "5005"
    has $s "-257"
    has $s "verify ok"
done

# third-party test suites
rc czech 0
has czech "Passed: 406, Failed: 0"
rc praxix 0
has praxix "All tests passed."
if [ -f selftest.z3 ]; then
    for v in 3 5; do
        rc selftest$v 0
        has selftest$v "selftest: all passed"
    done
fi

# screen mode, colour
rc input 0
scr INPUT.SCR > input.txt
for t in "char 97" "char 129" "char 13" "term 13 words 2 first known" \
         "term 133 words 1 first" "[tick][tick]" "timed term 0 ticks 2"; do
    check "input: $t" grep -qF -- "$t" input.txt
done
rc windows 0
check "windows: reverse upper window" [ "$(cell WIN.SCR 0 0)" = 71 ]
check "windows: erase in blue" [ "$(cell WIN.SCR 0 40)" = 17 ]
check "windows: upper text" [ "$(row WIN.SCR 0)" = UPPER-REVERSE ]
check "windows: set_cursor" [ "$(row WIN.SCR 2 | sed 's/^ *//')" = WRAPS-NOT ]
check "windows: erase_line" [ -z "$(row WIN.SCR 1)" ]
check "windows: red" [ "$(cell WIN.SCR 21 0)" = 04 ]
check "windows: yellow on green" [ "$(cell WIN.SCR 22 0)" = 2E ]
rc winmono 0
check "-m: reverse" [ "$(cell WINM.SCR 0 0)" = 70 ]
check "-m: no colour" [ "$(cell WINM.SCR 21 0)" = 07 ]
check "-m: italic underlined" [ "$(cell WINM.SCR 23 0)" = 01 ]
rc zorkscr 0
check "V3 status line" sh -c "python3 '$top/tests/screen.py' ZORK.SCR 80 --row 0 | grep -q '^ West of House .*Score: 0  Moves: 1'"
check "V3 status line reverse" [ "$(cell ZORK.SCR 0 5)" = 70 ]

# monochrome adapter
rc hwin 0
check "hercules: reverse" [ "$(cell HWIN.SCR 0 0)" = 70 ]
check "hercules: no colour" [ "$(cell HWIN.SCR 21 0)" = 07 ]
check "hercules: italic underlined" [ "$(cell HWIN.SCR 23 0)" = 01 ]
rc hzork 0
check "hercules: V3 status line" sh -c "python3 '$top/tests/screen.py' HZORK.SCR 80 --row 0 | grep -q '^ West of House'"

# Photopia's colours, and readable monochrome on the Hercules
main_attr() { scr "$1" 80 --attrs | tr ' ' '\n' | sort | uniq -c | sort -rn | awk 'NR == 1 { print $2 }'; }
for sc in $photopia_scenes; do
    k=${sc%%:*} want=${sc#*:}
    rc "p$k" 0
    check "photopia colour after $k commands: $want" [ "$(main_attr P$k.SCR)" = "$want" ]
    rc "hp$k" 0
    m=07                        # colours ignored: always white on black
    check "hercules photopia after $k commands: $m" [ "$(main_attr HP$k.SCR)" = "$m" ]
done

# save and restore
rc save5 0
has save5 "save result 1"
rc undor 0
has undor "restore_undo 0"
rc undos 0
has undos "restored"
has undos "restore_undo 0"
rc undof 0
has undof "restore failed"
has undof "undo ok"
has save5 "restored g0 11 stack 77"
check "save5: Quetzal file" sh -c "head -c 12 T1.SAV | tail -c 4 | grep -q IFZS"
rc zsave 0
check "zork1: restored inventory" sh -c "tr -d '\r' < $(out zsave) | sed -n '/^>inventory/,/^>/p' | grep -q leaflet"
check "zork1: restored room" sh -c "tr -d '\r' < $(out zsave) | sed -n '/^>look/,\$p' | grep -q 'West of House'"
rc zrestore 0
check "zork1: restore in a new session" sh -c "tr -d '\r' < $(out zrestore) | sed -n '/^>inventory/,/^>/p' | grep -q leaflet"
for s in zjunk zforeign; do
    rc $s 0
    has $s "[Restore failed:"
    check "$s: game unchanged" sh -c "tr -d '\r' < $(out $s) | sed -n '/^>inventory/,\$p' | grep -q 'A leaflet'"
done
has zforeign "different story"
if [ $interop = 1 ]; then
    for v in 3 5; do
        [ $v = 3 ] && r=R saved=R || r=2 saved=1
        for f in "dn${v}_save:$(out dn${v}_save):$saved" "frotz -L, V$v:fl$v.out:$r" \
                 "frotz save, V$v:fs$v.out:$saved" "dn${v}_load:$(out dn${v}_load):$r"; do
            n=${f%%:*}; rest=${f#*:}; o=${rest%%:*}; res=${rest#*:}
            check "$n: frames" sh -c "tr -d '\r' < '$o' | grep -q 'c $res 555 32 31' &&
                tr -d '\r' < '$o' | grep -q '^b 333 444 7 21' &&
                tr -d '\r' < '$o' | grep -q '^a 1000 222 8 12 11' &&
                tr -d '\r' < '$o' | grep -q '^main 99'"
        done
        rc dn${v}_save 0
        rc dn${v}_load 0
    done
fi
for k in $qkinds umem; do
    q=q_$(echo $k | tr - _)
    rc $q 0
    case $k in
    anno|umem)
        check "restore, $k: restored" sh -c "tr -d '\r' < $(out $q) | sed -n '/^>inventory/,\$p' | grep -q 'A leaflet'" ;;
    *)
        has $q "[Restore failed:"
        check "restore, $k: game unchanged" sh -c "tr -d '\r' < $(out $q) | sed -n '/^>inventory/,\$p' | grep -q 'empty-handed'" ;;
    esac
done
rc zresave 0
rc zrerest 0
check "zork1: save replaced, restored" sh -c "tr -d '\r' < $(out zrerest) | sed -n '/^>look/,\$p' | grep -q 'North of House'"
rc zalias 0
rc zalias2 0
check "zork1: save to a name truncated to a temporary name" sh -c "tr -d '\r' < $(out zalias2) | sed -n '/^>inventory/,\$p' | grep -q 'A leaflet'"
for f in 'Z16SAVE.$$$' 'Z16S0000.$$$' 'Z16B0000.$$$'; do
    check "save: unrelated $f untouched" sh -c "tr -d '\r' < '$f' | grep -qx unrelated"
done
check "save: no temporary or backup files left" \
    [ "$(ls | grep -ci '^z16[sb]')" = 4 ]

# GRSAVE
for s in gz1 gz2 gz3 gr1 gr2 gr3 gdrive gnames gmine groot gup gmoved gabs \
         gdsave gdrest gdrel gdrelr gqdrive gblock gnodir gunset gdriveroot; do
    rc $s 0
done
has gz1 'Save to file [C:\SAVES\ZORK123\ZORK1.SAV]'
check "GRSAVE: three games, three saves in one directory" \
    [ "$(ls SAVES/ZORK123 | tr '\n' ' ')" = "MINE.SAV ZORK1.SAV ZORK2.SAV ZORK3.SAV " ]
for i in 2 3; do
    check "GRSAVE: Zork $i restores its own save" sh -c "tr -d '\r' < $(out gr$i) | grep -q 'Ok\.' && ! grep -q 'Restore failed' $(out gr$i)"
done
for s in gr1 gdrive gmine groot gup gmoved gabs gdrest gdrelr; do
    check "GRSAVE: $s restored" sh -c "tr -d '\r' < $(out $s) | sed -n '/^>inventory/,\$p' | grep -q 'A leaflet'"
done
check "GRSAVE: explicit path as typed" [ -f EXPL.SAV ]
has gblock 'cannot create the directory C:\BLOCK.'
has gnodir 'Restore failed: cannot open'
check "GRSAVE: restore makes no directory" [ ! -d NOSAVES ]
check "GRSAVE unset: saved beside the story" [ -f MOVED/GAMES/ZORK123/ZORK1.SAV ]
check "GRSAVE: nothing ever saved beside the stories" \
    [ "$(ls GAMES/ZORK123 | tr '\n' ' ')" = "ZORK1.Z3 ZORK2.Z3 ZORK3.Z3 " ]
# the other drive: saves from C: to D:, and a story found through D:'s
# current directory (C:'s being elsewhere)
has gdsave 'Save to file [D:\SAVES\ZORK123\ZORK1.SAV]'
check "GRSAVE on D:: saved there" [ -f D/SAVES/ZORK123/ZORK1.SAV ]
has gdrel 'Save to file [D:\SAVES\ZORKD\ZORK1.SAV]'
check "GRSAVE: D:STORY in D:'s current directory" [ -f D/SAVES/ZORKD/ZORK1.SAV ]
# a save drive that does not exist: refused, said, saved nowhere
check "GRSAVE on a missing drive: refused twice" \
    [ "$(tr -d '\r' < $(out gqdrive) | grep -c 'cannot create the directory Q:\\SAVES\.')" = 2 ]
check "GRSAVE on a missing drive: no save anywhere" [ -z "$(find . -iname QTEST.SAV)" ]
has gdriveroot 'GRSAVE is not used: the story is in a root directory'
check "GRSAVE, story in a root directory: saved as typed" [ -f GROOT.SAV ]

# low memory: refused cleanly, or a smaller cache
rc lowmem 2
rc lowcache 0
has lowcache "instructions"
check "lowcache: cache shrank" sh -c "tr -d '\r' < $(out lowcache) | grep -q 'cache [0-9]* KiB' && ! grep -q 'cache 64 KiB' $(out lowcache)"
rc minmem 0
has minmem "cache 4 KiB"

# complete games
for name in $walks; do
    rc "w_$name" 0
    w="$top/tests/walkthroughs/$name.txt"
    sed -n 's/^# expect: *//p' "$w" > expect.lst
    while IFS= read -r phrase; do
        has "w_$name" "$phrase"
    done < expect.lst
    grep 'z16: cache' "$(out "w_$name")" | sed "s/^/    $name: /"
done

# ------------------------------------------------------------------

echo "$pass passed, $fail failed"
if [ "$fail" -ne 0 ] || [ "${KEEP:-0}" = 1 ]; then
    echo "work directory: $work"
else
    rm -rf "$work"
fi
[ "$fail" -eq 0 ]
