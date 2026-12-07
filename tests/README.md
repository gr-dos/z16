# z16 tests

    make test-host    # tests/host.sh: the VM, built with the host compiler
    make test         # tests/run.sh: z16.exe under DOSBox-X as an 8086

Both fetch the fixtures first (`make fixtures`) and need `python3`.
Both suites also check that Quetzal saves cross both ways between z16
and frotz (`dfrotz`, from the distribution's `frotz` package; `DFROTZ=`
to choose another); they skip that without dfrotz unless
`Z16_INTEROP=1`, which CI sets. With `inform6` installed (Debian and
Ubuntu: `inform6-compiler` and `inform6-library`), `make` builds the
stories in `tests/inform` first and both suites play them; without it
they are skipped with a note, unless `Z16_INFORM=1` (CI).
`make test` also needs `dosbox-x`; it runs z16.exe on an emulated 8086
(`cputype=8086`), as a CGA machine and as a Hercules (monochrome)
machine. `KEEP=1` keeps a suite's work directory; `Z16_WALK=0` skips
the complete games in `run.sh`.

| File | What |
|---|---|
| `host.sh` | Host-build suite: command line, unloadable stories, diagnostic stories, CZECH, Praxix, screen dumps, save/restore, `GRSAVE` save directories, low memory, cache sizes, complete games |
| `run.sh` | The same areas checked on z16.exe in DOS, plus the Hercules adapter and DOS low-memory runs |
| `zasm.py` | A small Z-code assembler (independently written for z16) |
| `stories.py` | Builds the diagnostic and malformed stories with `zasm.py` |
| `quetzal.py` | Lists a Quetzal file's chunks, converts CMem to UMem, and makes broken saves for the restore tests |
| `screen.py` | Reads the `-S` screen dumps (character, attribute pairs) |
| `eat.c` | `eat KB PROG`: runs PROG with only KB KiB of conventional memory free (built as `build/eat.exe`) |
| `inform/selftest.inf` | Inform 6 without the library, built as V3 and V5: checks the arithmetic, objects, properties, arrays, calls, output streams and input the compiler generates |
| `inform/beacon.inf` | A small game on the Inform 6 standard library (V5), played to its end by `walkthroughs/beacon.txt` |
| `walkthroughs/*.txt` | Complete games: commands, with `# seed:` and `# expect:` lines |

## Walkthroughs

Each file plays a game from the start to its ending in stream mode,
with the random seed in its `# seed:` line (`z16 -s SEED`), so every
random event repeats. The tests require every `# expect:` phrase and,
in `host.sh`, an identical transcript with the smallest cache (`-c 0`,
4 KiB, which keeps replacing pages). They are command lists written for
these tests by playing the games with z16; any change to a command
changes the later random events, so a file and its seed go together.

| Game | Release | Seed | Commands | Result |
|---|---|---|---|---|
| Zork I | 119 / 880429 | 1 | 374 | 350 of 350 points, the stone barrow |
| Zork II | 63 / 860811 | 1 | 322 | 400 of 400 points, the Wizard's domain |
| Zork III | 25 / 860811 | 2 | 220 | 7 of 7, the Dungeon Master |
| Photopia | 1 / 120416 | 1 | 142 | every scene, to the nursery and the closing card |
| Beacon | 1 / 261206 | 1 | 36 | 4 of 4, with undo and save/restore on the way |

In stream mode each "press a key" pause (`read_char`) reads a line;
Photopia's walkthrough answers them with lines holding `k`, and the
screen-mode colour tests turn those into single key presses.

## Fixtures: provenance and licences

`scripts/fetch-fixtures` downloads these into `build/fixtures`, each
checked against a pinned SHA-256. None is committed here.

| File | Source | Licence |
|---|---|---|
| `zork1.z3` | `COMPILED/zork1.z3` in github.com/historicalsource/zork1 at `97b7b3d6` | MIT (Microsoft, 2025), `zork1.LICENSE` fetched with it |
| `zork2.z3` | `COMPILED/zork2.z3` in historicalsource/zork2 at `3da96610` | MIT, `zork2.LICENSE` |
| `zork3.z3` | `COMPILED/zork3.z3` in historicalsource/zork3 at `3ec9ed41` | MIT, `zork3.LICENSE` |
| `photopia.z5` | IF Archive, `games/zcode/photopia.z5` (Adam Cadre, release 1 / 120416) | freeware; not redistributed by this repository, downloaded for testing |
| `czech.z5` | IF Archive, `infocom/interpreters/tools/czech_0_8.zip` | Copyright (C) 2003 Amir Karger; use, distribution and modification allowed with the notice (`README.txt`, fetched with it) |
| `praxix.z5` | IF Archive, `infocom/interpreters/tools/praxix.zip` | public domain (Zarf and Dannii; `praxix.inf`) |

The Zork story files are the compiled artifacts in Microsoft's
MIT-licensed repositories, used as they are: they were not rebuilt with
ZILF for these tests (see the README, "Limitations and outstanding
work"). The walkthroughs contain no game text beyond the short
`# expect:` phrases.

The diagnostic stories (`stories.py`), the Inform 6 sources in
`inform/` and everything else in this directory are part of z16 and
MIT-licensed. The Inform 6 stories are built with the distribution's
Inform 6 (6.42 and library 6.12.6 on Ubuntu 26.04; CI uses whatever
ubuntu-latest packages), so unlike the fixtures they are not pinned by
hash: the tests check their behaviour, not their bytes. Library 6.12
no longer builds V3 games, so V3 Inform code is covered by `selftest`
alone; PunyInform (the V3 library) is not packaged and not yet used.

## Quetzal interoperability

The reference interpreter is frotz's dumb interface, `dfrotz`, from the
distribution package: frotz 2.55 (Debian `2.55+dfsg-3`) where these
tests were written, 2.54 on CI's Ubuntu runner (`ci.yml` logs the
version with `dpkg-query`). It is the distribution's build, not pinned
to a source revision; the tests allow for the one difference met
between the two (2.55 adds `.qzl` to the name typed for a save).

| Story | z16 saves, frotz loads (`dfrotz -L`) | frotz saves, z16 restores |
|---|---|---|
| Zork I (V3) | the leaflet carried, the room | the same |
| Photopia (V5) | the second scene's room | the same |
| `nest3.z3`, `nest5.z5` | every frame, local and stack value | the same |

`nest` (`stories.py`) saves three routines deep, with locals and values
on every routine's evaluation stack; after the save, or a restore
landing there, each routine prints its locals and stack as it returns,
so the frames, the save's branch (V3) or stored result (V5: 1 after
saving, 2 after a restore) and the play after it are all checked. Both
interpreters write compressed memory (CMem); frotz has no option to
write UMem, so `quetzal.py umem` turns z16's save into UMem for frotz
to load, and z16 restores UMem too. `host.sh` runs all of this with the
host build; `run.sh` runs the `nest` saves with z16.exe in DOS (frotz
loading and writing its saves between the CGA and Hercules batches).

## GRSAVE save directories

Both suites build a games tree, `GAMES\ZORK123` with the three Zork
stories (as `ZORK1.Z3`, `ZORK2.Z3`, `ZORK3.Z3`) and a copy of it moved
under `MOVED`; `run.sh` also mounts a second drive, `D:` (the work
directory's `D`), with `D:\DGAMES\ZORKD\ZORK1.Z3`. They check, with `GRSAVE` pointing at a save directory
that does not exist yet:

| | `host.sh` | `run.sh` (DOS) |
|---|---|---|
| unset, empty or blank `GRSAVE`: saves beside the story | ✓ | unset |
| no save ever appears beside the stories while `GRSAVE` is set | ✓ | ✓ |
| the directories made by the first save; the default name offered in full | ✓ | ✓ |
| all three Zork games in one save directory, each restoring its own save | ✓ | ✓ |
| an existing save directory: the save replaced, nothing left over | ✓ | ✓ |
| the story given from within its directory, from the games root, with `..` and `.`, as an absolute path, drive-relative (`C:ZORK1.Z3`, and `D:ZORK1.Z3` in D:'s current directory while C:'s is elsewhere) | ✓ (not drive-relative) | ✓ |
| `GRSAVE=D:\SAVES` with the stories on C: (a second mounted drive) | | ✓ |
| a save drive that does not exist: refused and said, no save on C: | | ✓ |
| the games root moved: the same saves found | ✓ | ✓ |
| a bare name typed goes to the save directory; a path is used as typed | ✓ | ✓ |
| a directory that cannot be made (a file in the way): the save fails and says so, nothing written elsewhere | ✓ | ✓ |
| a restore from a missing save directory makes none | ✓ | ✓ |
| a write failure in the save directory: the old save kept | ✓ | |
| directory names in capitals and 8.3; a trailing separator; spaces around the value | ✓ | |
| the length limit exactly: the longest `GRSAVE` that fits and one character more, without and with a trailing separator or colon | ✓ | |
| the story's directory cannot be found (too long a current directory): default and bare names refused, a path used as typed, nothing saved beside the story | ✓ | |
| an absolute `GRSAVE` (host: when the work directory's path leaves room; elsewhere `GRSAVE` is relative to z16's directory) | ✓ | ✓ |
| a story in a root directory: `GRSAVE` not used, and said | | ✓ |
| V5 auxiliary files in the save directory | ✓ | |

`host.sh` unsets `GRSAVE` for everything else, and in `run.sh` the
batch file clears it again after these steps.
