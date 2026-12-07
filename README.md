# z16

A text-only Z-machine interpreter for 16-bit DOS: it plays Version 3
and Version 5 story files, such as Infocom's Zork trilogy and modern
Inform 6 and PunyInform games like Adam Cadre's *Photopia*, on any PC
from an 8088 up, in conventional memory, on monochrome or colour
displays.

`z16.exe` is a small-model, real-mode 8086 executable built with Open
Watcom and [libc16](https://github.com/gr-dos/libc16), following the
conventions of [hello16](https://github.com/gr-dos/hello16) (layout 1,
C only). It implements the [Z-Machine Standard
1.0](https://www.inform-fiction.org/zmachine/standards/current/)
independently; no code from other interpreters is used. Graphics and
Version 6 are permanently out of scope.

## Usage

    z16 [OPTION]... STORY

    z16 ZORK1.Z3           play a story; the version comes from its header
    z16 -m PHOTOPIA.Z5     monochrome, even on a colour adapter
    z16 --help             show help (also -h, -?)
    z16 --version          show version: z16 (dos-z16) 0.01

| Option | Meaning |
|---|---|
| `-c KB` | story cache size in KiB (default 64; `0` for the minimum, 4 KiB) |
| `-m` | monochrome: ignore colours, use MDA attributes |
| `-d` | stream mode (below); the default when standard input is redirected |
| `-w COLS` | stream mode line width (default 80; `0` for no wrapping) |
| `-s SEED` | fixed random seed, for repeatable games |
| `-u LEVELS` | levels of undo, 0 to 8 (default 1; `0` saves memory and turns undo off) |
| `-k FILE` | read keystrokes from FILE first; the game ends when they run out (testing) |
| `-S FILE` | write the screen as character, attribute pairs to FILE at exit (testing) |
| `-v` | report cache size, hits, misses and elapsed BIOS ticks at exit |

Paths are ordinary DOS paths. Options and the story may come in any
order. The environment variable `GRSAVE` chooses a save directory
(below, "Save directory").

### Exit status

| Status | Meaning |
|---|---|
| 0 | the game ended: it quit, or input ran out |
| 1 | bad option or operand |
| 2 | the story could not be loaded: missing, unreadable, truncated, malformed, an unsupported version, or not enough memory |
| 3 | fatal error during play: illegal opcode, stack overflow or underflow, a write outside dynamic memory, division by zero, a read past the end of the story, a disk error reading it |

Messages go to standard error (`z16: fatal error: ... at PC $xxxxx`).

### Controls

| Key | In line input |
|---|---|
| Enter | send the line |
| Backspace, Delete | delete the last character |
| Esc | clear the line |
| Up, Down | earlier and later commands (the last 8), unless the game uses them |
| F1-F12, cursor keys | passed to the game when it asks for them (V5 terminating characters, `read_char`) |

`[MORE]` appears when a screenful of text has scrolled by; press any
key. Games' own commands work as usual: `save`, `restore`, `restart`,
`undo` (V5), `script` / `unscript` (transcript), `quit`.

### Stream mode

With `-d`, or when standard input is not the console (`z16 GAME.Z5
<CMDS.TXT >OUT.TXT`), z16 prints the main window's text to standard
output, wrapped at 80 columns, and reads each command as a line of
standard input, echoing it. The status line and upper window are not
shown, and each "press a key" pause reads a line. Input running out
ends the game with status 0. The tests use this for complete
walkthroughs (`tests/README.md`).

### Saving

`save` asks for a file name, offering `STORY.SAV` (the story's name)
or the last name used; type a name or press Enter. Saves are standard
Quetzal (IFZS) files, the format other interpreters use (the tests
check that saves cross both ways with frotz: see "Quetzal
interoperability" in `tests/README.md`), holding the story's release,
serial number and checksum: restoring a save made for a different
story is refused.

A save is written to a new file in the target's directory, under an
unused name (`Z16S0000.$$$`, `Z16S0001.$$$`, ...) and never over an
existing file. Only once it is complete and closed without error does
it replace the old save: the old file is renamed to `Z16Bnnnn.$$$`,
the new one renamed into place, and the old one deleted. If the
rename fails the old file is renamed back; if even that fails, z16
says which file is which and keeps both. So a full disk, a write,
close or rename error never loses an existing save. Auxiliary files
(V5 tables) are written the same way.

A restore checks the whole file before it changes anything: the
container (every length against the file's size, each required chunk
present once), story identity, memory size, every stack frame. A
truncated, corrupt or foreign file is refused with `[Restore failed:
...]` and the game carries on as it was. Only if the file cannot be
read a second time, after passing the checks (a disk error, a floppy
taken out in between), does z16 stop with exit status 3, as the game
would be half restored.

The transcript (`script`) asks for a file name too (default
`STORY.TXT`); command recording and playback (output stream 4, input
stream 1) use `STORY.REC`.

### Save directory (`GRSAVE`)

z16 follows the GR-DOS convention for keeping saves apart from the
games: if the environment variable `GRSAVE` names a directory, each
game saves in a subdirectory of it named after the directory its story
file is in.

    SET GRSAVE=D:\SAVES
    CD \GAMES\ZORK123
    Z16 ZORK1.Z3            saves to D:\SAVES\ZORK123\ZORK1.SAV

- The game's directory is the story file's own, whatever the current
  directory: `Z16 ZORK1.Z3` inside `C:\GAMES\ZORK123`, `Z16
  ZORK123\ZORK1.Z3` from `C:\GAMES`, `Z16 ..\ZORK123\ZORK1.Z3` and
  `Z16 C:\GAMES\ZORK123\ZORK1.Z3` all save in `D:\SAVES\ZORK123`. Its
  name is taken as DOS keeps it, in capitals and cut to 8.3. Moving
  the whole games directory (`C:\GAMES` to `E:\OLD\GAMES`) keeps the
  same save directory; so does any other games directory with a
  `ZORK123` in it, which is the point: saves follow the game, not the
  disk it is on.
- Stories in one directory share its save directory but keep their own
  default names: Zork I, II and III in `ZORK123` save to `ZORK1.SAV`,
  `ZORK2.SAV` and `ZORK3.SAV`, and a restore of another story's save is
  refused as always.
- The `save` and `restore` prompts offer the full name
  (`D:\SAVES\ZORK123\ZORK1.SAV`). A bare name typed (`MINE.SAV`, no
  drive or directory) goes in the save directory too; a name with a
  drive or a directory (`A:MINE.SAV`, `C:\MINE.SAV`, `.\MINE.SAV`) is
  used as typed. V5 auxiliary files (a game's `save` with a table) are
  placed the same way; transcripts and command recordings are not.
- A save creates `GRSAVE` and the game's directory in it when they are
  missing. If one cannot be created (no such drive, a file in the way,
  a write-protected disk), the save fails with `[Save failed: cannot
  create the directory ...]`; z16 never saves somewhere else instead.
  A restore never creates a directory. Saves in the save directory are
  replaced as safely as anywhere else (above).
- If the story is in a root directory (`C:\ZORK1.Z3`) there is no
  game directory name, and z16 does not invent one or share `GRSAVE`
  itself between games: `GRSAVE` is not used, saves go where they would
  without it, and each prompt says so first (`[GRSAVE is not used: the
  story is in a root directory.]`).
- If the story's directory cannot be found at all (DOS cannot report
  the current directory, or the path is too long to follow), z16 does
  not fall back to the story's disk: default and bare names are refused
  with `[GRSAVE: cannot find the story's directory; give a drive or
  directory.]`, and a name with a drive or directory still works.
- `GRSAVE` unset, empty or only spaces: saves go where they always did
  (a bare name in the current directory). Spaces around the value
  (`SET GRSAVE= D:\SAVES`) are ignored, and a trailing `\` is allowed.
  Give a full path with a drive: a relative one is taken from the
  current directory. `GRSAVE`, a `\` (unless it already ends in `\` or
  a drive's `:`), the game's directory, a `\` and the longest 8.3 name
  (12 characters) must fit in 79 characters (DOS itself allows 64 for a
  directory): `GRSAVE=D:\SAVES` with `ZORK123` uses 29. If it does not
  fit, bare names are refused with `[The GRSAVE directory name is too
  long.]` and a full path can still be typed.

z16 reads only `GRSAVE` itself, with DOS calls available since DOS 2;
it needs nothing from GR-DOS and works the same on MS-DOS and PC-DOS.
On a GR-DOS CompactFlash installation `deploy-cf` sets `GRSAVE=D:\SAVES`
in `AUTOEXEC.BAT`; elsewhere, put a `SET GRSAVE=...` line there
yourself.

## Support

| | |
|---|---|
| Story versions | 3 and 5 (raw story files, any name; Infocom, Inform 6, PunyInform). 1, 2, 4, 7 and 8 are refused for now (8 is a natural next step); 6 (graphics) is permanently out of scope |
| Standard | 1.0, as advertised in the header; interpreter number 6 (IBM PC), version A |
| CPU | 8088/8086 and up (NEC V20, 286, 386...); 8086 instructions only, real mode |
| DOS | 2.0 or later (libc16's requirement); no ANSI.SYS, EMS or XMS |
| Display | text mode, 80x25 or more columns/rows as the BIOS reports: MDA and Hercules (B000h), CGA, EGA, VGA (B800h); a graphics mode is switched to 80x25 colour text |
| Colour | the 8 Z-machine colours (and the greys) on colour adapters, dark backgrounds only so CGA never blinks; with `-m` or a monochrome adapter colours are ignored and text stays white on black |
| Styles | reverse video; bold as bright; italic as underline on monochrome adapters (not advertised to the game); fixed pitch always |
| Windows | V3 status line and upper window; V5 upper and lower windows, cursor positioning, erase window/line, word-wrapped scrolling lower window, `buffer_mode`, `print_table` |
| Input | line input with editing and history, `read_char`, V5 terminating characters, timed input with interrupt routines (BIOS clock) |
| Streams | screen, transcript, memory tables (nested 16 deep), command record and playback |
| Other | `save`/`restore` (Quetzal), auxiliary table save/restore, `save_undo`/`restore_undo` (up to 8 levels), `verify`, `restart`, `random` (seeded, or predictable for seeds under 1000), `catch`/`throw`, Unicode output (`print_unicode`, `check_unicode`) |
| Sound | not advertised; `sound_effect` 1 and 2 beep on the PC speaker, others are ignored |

### Characters

ZSCII 32-126 is printed as is. The accented characters (ZSCII 155-223,
or a game's own Unicode table) and `print_unicode` go through Unicode
to code page 437, the IBM PC's character set: characters CP437 has are
shown as themselves (ä ö ü é à ç ñ å æ £ « » ¡ ¿ and so on), and the
rest as their base letter (Ë as E, õ as o, Œ as O) or `?`. Typed CP437
characters with a ZSCII equivalent are passed to the game. Transcripts
and stream mode use CP437 too.

## Memory

z16 needs no EMS, XMS or protected mode: everything is in conventional
memory, and it never uses the C heap (in the small model libc16's heap
grows the program's own memory block, which DOS blocks allocated above
it would prevent).

- **Program:** 55.0 KiB loaded (56,272 bytes, the `Memory size` of
  `z16.map`; `z16.exe` is 35.7 KiB on disk): 30.5 KiB of code and 24.5
  KiB of data, of which 6 KiB is the C stack and 6 KiB the Z-machine's
  evaluation stack and call frames (2048 words of stack and locals, 128
  nested calls). Save and restore share one file buffer and one page
  buffer, as they never run at once.
- **Dynamic memory:** the story's writable memory stays resident, in
  its own DOS memory block (11-13 KiB for the Zork games and Photopia).
- **Cache:** every other byte of the story is read from the story file
  through a cache of 512-byte pages, replaced least recently used
  first, in a second DOS block: 64 KiB by default (`-c`). A story that
  fits is read once. If memory is short the cache shrinks, down to 4
  KiB, and the game still plays, more slowly.
- **Undo:** one level by default, the size of dynamic memory plus 6
  KiB (`-u`), allocated only if memory allows; otherwise the game is
  told undo is unavailable.

Measured with `tests/eat.c` (`eat KB z16.exe ...`, which leaves only
KB KiB of conventional memory free and runs z16 in it), in DOSBox-X
2026.01.02 as an 8086 CGA machine (`cputype=8086`, `core=normal`), with
the build from libc16 0.21 described above, in stream mode, at 1 KiB
steps. For `-c 0 -u 0`, "needed" is the least that plays: 1 KiB less
is refused with "not enough memory".

| Story | Settings | Free conventional memory needed |
|---|---|---|
| Photopia (234 KiB, V5) | `-c 0 -u 0` | 74 KiB (`tests/run.sh` checks it) |
| Zork I (85 KiB, V3) | `-c 0 -u 0` | 72 KiB |
| Photopia | defaults (64 KiB cache, 1 undo level) | 152 KiB; from 134 KiB the full cache without undo; with less the cache shrinks automatically (100 KiB free: a 16 KiB cache; 80 KiB: 8 KiB) |

So any PC with 128 KiB plays these games, and 256 KiB plays them with
the full default cache.

### Performance

Measured in DOSBox-X as an 8086 with `cpu cycles=fixed 240`, which runs
4 million simple 8086 instructions in 17.6 seconds: roughly a 4.77 MHz
IBM PC/XT, but not calibrated against real hardware. Times are from
`-v` (BIOS ticks) in stream mode:

| Run | Z-machine instructions | Time | |
|---|---|---|---|
| Zork I, first 100 walkthrough commands | 180,945 | 251 s | 2.5 s per command |
| Zork I, the whole game (374 commands) | about 680,000 | 17 min | before the last optimisation, 8% slower |
| Photopia, opening to the first scene | 28,979 | 38 s | |
| A tight `add`/`inc_chk`/`jump` loop | 60,000 | 54 s | about 1,100 instructions per second |

So on an original 4.77 MHz 8088 z16 plays, but slowly: most Zork
commands take one to three seconds. A V20, 286 or 386 should be several
times faster; the hardware tests will tell. With `cpu cycles=max` the
whole of Photopia runs in about 2 seconds.

The cache size hardly matters on DOSBox-X's fast emulated disk:

| Run | Cache | Misses | Time |
|---|---|---|---|
| Zork I, whole game | 64 KiB | 136 (every page once) | 18,672 ticks |
| Zork I, whole game | 16 KiB | 2,213 | 18,799 ticks (+0.7%) |
| Photopia opening | 64 KiB | 88 | 772 ticks |
| Photopia opening | 4 KiB (`-c 0`) | 391 | 779 ticks (+1%) |

On a floppy disk each miss costs far more, which is why the default
cache holds all of a typical V3 game. Whole walkthroughs on the default
cache (hits count cache lookups: jumps to another page, and data reads
outside dynamic memory):

| Game | Hits | Misses |
|---|---|---|
| Photopia | 185,437 | 408 |
| Zork I | 66,313 | 135 |
| Zork II | 62,396 | 149 |
| Zork III | 42,614 | 136 |

## Building

Everything is built and tested on Linux with GNU make, the Open Watcom
snapshot libc16 pins, and libc16 itself (no Open Watcom runtime or
headers):

    make              # builds z16.exe (fetches the pinned libc16 and Open Watcom)
    make test         # DOS tests: z16.exe under DOSBox-X as an 8086
    make host         # the same interpreter built with cc, build/host/z16
    make test-host    # VM tests with the host build
    make fixtures     # the pinned third-party test stories
    make clean

`make` runs `scripts/fetch-libc16`, which downloads the libc16 release
pinned there (version and SHA-256) into `build/libc16`; its
`tools/fetch-watcom` fetches the Open Watcom snapshot into `build/tools`,
also checked by SHA-256. To build against a local libc16 checkout:

    make LIBC16_ROOT=../libc16

The compiler flags are libc16's consumer flags for the small model:
`wcc -zl -zld -x -ms -0 -os -s -bt=dos`, linked with `wlink option
nodefaultlibs`. Story memory is reached through `__far` pointers to
DOS memory blocks (INT 21h function 48h); nothing else needs a larger
model. The build is reproducible: the same sources and pins give the
same `z16.exe`.

`make test` and `make test-host` need `dosbox-x` (override with
`DOSBOX=`), `python3`, `curl`, `unzip` and `sha256sum`; set `KEEP=1` to
keep their work directories. See `tests/README.md` for what they cover,
the walkthroughs, and the provenance and licences of the test stories,
none of which is committed here.

## Source

| File | |
|---|---|
| `src/z16.c` | command line, startup, fatal errors |
| `src/mem.c` | story loading and checks, resident dynamic memory, page cache |
| `src/vm.c` | instruction decoding, opcodes, calls, header, random numbers |
| `src/obj.c` | objects, attributes, properties |
| `src/text.c` | Z-strings, alphabets, dictionary, tokenising, character sets |
| `src/io.c` | output and input streams, `read`, the status line |
| `src/screen.c` | windows, styles, colours and input on the text screen; stream mode |
| `src/save.c` | Quetzal save/restore, undo, auxiliary files |
| `src/os_dos.c` | DOS: files, memory blocks, video memory, BIOS keyboard and clock |
| `src/os_host.c` | the host stand-in for tests only |

## Limitations and outstanding work

- Versions 1, 2, 4, 7 and 8 are refused (8 would mainly need larger
  packed addresses and a 512 KiB page table).
- No Standard 1.1 features (`set_true_colour`, the 1.1 header flags):
  z16 advertises 1.0.
- Italic is not advertised and is shown as underline only on monochrome
  adapters. Font 3 (character graphics) is reported unavailable.
- The lower window always starts at the top (V5) or bottom (V3) line; a
  game cannot position its cursor there (Standard: V6 only).
- CGA "snow" is not avoided when writing to video memory on an original
  IBM CGA.
- Timed input reads the BIOS tick count, which restarts at midnight; a
  timeout that spans midnight ends early.
- The Zork story files in the tests are the compiled artifacts from
  Microsoft's MIT-licensed repositories, not rebuilt from the ZIL
  sources with ZILF. Inform 6 code is tested with our own stories
  (`tests/inform`, V3 and V5); PunyInform games are not yet.
- **Hardware validation** is planned for 0.02; every result in 0.01 is
  from DOSBox-X configured as an 8086 (`cputype=8086`), CGA and Hercules:

  | Machine | CPU | Status |
  |---|---|---|
  | phaistos | NEC V20 | planned for 0.02 |
  | julian | 286 | planned for 0.02 |
  | miles | 386 | planned for 0.02 |

  The Hitchhiker's Guide to the Galaxy (V3) is a private compatibility
  target, to be played from a legally owned copy; it is never committed
  or needed by CI, and has not been tested yet.

## License

MIT. See `LICENSE`.
