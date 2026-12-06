#!/bin/sh
#
# Test z16.exe under DOSBox-X.
#
# One batch file runs every DOS-side step, and the results are checked
# on the host afterwards.  Each step N records z16's exit status in
# RN.TXT and its standard output in ON.TXT.  DOS cannot redirect
# standard error, so diagnostics are not checked.  rc.bat uses goto
# rather than "if errorlevel N echo ... >file" because the DOSBox-X
# shell opens the redirection even when the test is false.
#
# DOSBox-X runs as an 8086 ("cputype=8086", "machine=cga", or
# "machine=hercules" for the monochrome steps), so an instruction newer
# than the 8086 is an invalid-opcode crash and a failed step.
#
# To add a test: add a step to the batch file (command, then
# "call rc N") and the matching rc/expect/check lines below.
#
# Usage: tests/run.sh [path/to/z16.exe]
# Environment: DOSBOX (default dosbox-x), KEEP=1 to keep the work
#              directory, Z16_FIXTURES (default build/fixtures) for the
#              downloaded stories of tests/games.sh.

set -u

top=$(cd "$(dirname "$0")/.." && pwd)
exe=${1:-$top/z16.exe}
DOSBOX=${DOSBOX:-dosbox-x}

command -v "$DOSBOX" >/dev/null || { echo "$DOSBOX not found" >&2; exit 2; }
[ -f "$exe" ] || { echo "$exe not found" >&2; exit 2; }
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

cat > steps.bat <<'EOS'
@echo off
rem --- help and version
z16 --help >o1.txt
call rc 1
z16 -h >o2.txt
call rc 2
z16 -? >o3.txt
call rc 3
z16 --version >o4.txt
call rc 4
rem --- usage errors
z16 --bogus >o5.txt
call rc 5
z16 >o6.txt
call rc 6
z16 a.z3 b.z3 >o7.txt
call rc 7
EOS

# dosbox MACHINE STEPS-FILE: run a batch file in an emulated 8086
dosbox() {
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 600 \
        "$DOSBOX" -defaultconf -silent -nogui -nomenu \
        -set "dosbox machine=$1" -set "cpu cputype=8086" -set "cpu core=normal" \
        -set "cpu cycles=max" \
        -c "mount c \"$work\"" -c "c:" \
        -c "$2" -c "exit" >>dosbox.log 2>&1
}

dosbox cga steps.bat

# ------------------------------------------------------------------
# checks

ok()     { pass=$((pass + 1)); }
not_ok() { echo "FAIL: $*"; fail=$((fail + 1)); }

# check NAME COMMAND...
check() {
    name=$1
    shift
    if "$@"; then ok; else not_ok "$name"; fi
}

# rc STEP EXPECTED-STATUS
rc() {
    got=$(tr -d ' \r' < "R$1.TXT" 2>/dev/null | sed 's/^rc//')
    if [ "$got" = "$2" ]; then
        ok
    else
        not_ok "step $1: exit status ${got:-missing}, expected $2"
    fi
}

# expect STEP < expected-lines; compares ON.TXT with CRs removed
expect() {
    tr -d '\r' < "O$1.TXT" 2>/dev/null > got.txt
    cat > want.txt
    if cmp -s got.txt want.txt; then
        ok
    else
        not_ok "step $1: output differs"
        diff want.txt got.txt | sed 's/^/    /'
    fi
}

# help and version
rc 1 0
check "step 1: help" grep -q '^Usage: z16' O1.TXT
rc 2 0
check "step 2: -h same as --help" cmp -s O1.TXT O2.TXT
rc 3 0
check "step 3: -? same as --help" cmp -s O1.TXT O3.TXT
rc 4 0
expect 4 <<EOS
z16 (dos-z16) $(cat "$top/VERSION")
EOS

# usage errors
rc 5 1
expect 5 < /dev/null
rc 6 1
rc 7 1

# ------------------------------------------------------------------

echo "$pass passed, $fail failed"
if [ "$fail" -ne 0 ] || [ "${KEEP:-0}" = 1 ]; then
    echo "work directory: $work"
else
    rm -rf "$work"
fi
[ "$fail" -eq 0 ]
