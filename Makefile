# Build z16.exe for 16-bit MS-DOS with Open Watcom and libc16.
#   make                         fetch the pinned libc16 release into
#                                build/libc16, then build z16.exe
#   make LIBC16_ROOT=../libc16   use a libc16 checkout built with its make
#   make test                    DOS tests under DOSBox-X (tests/run.sh)
#   make host                    host (gcc) build for VM tests, build/host/z16
#   make test-host               VM tests with the host build (tests/host.sh)
#   make fixtures                fetch the pinned test stories
#   make clean
#
# z16.exe is compiled and linked against libc16 only (its ABI is in
# libc16's docs/ABI.md), with the Open Watcom snapshot libc16 was built
# with: the libc16 tree's tools/fetch-watcom fetches it into build/tools.
# Small model; story memory lives in DOS-allocated far blocks (README,
# "Memory").

LIBC16_ROOT ?= build/libc16
# A release tree, or a checkout, whose make stages the same layout in
# build/stage.
LIBC16_DIR  := $(if $(wildcard $(LIBC16_ROOT)/build/stage/VERSION),$(LIBC16_ROOT)/build/stage,$(LIBC16_ROOT))
LIBC16      := $(LIBC16_DIR)/lib/LIBC16.LIB
TOOLS_ENV   := build/tools.env
WATCOM_ENV   = . ./$(TOOLS_ENV) && PATH=$$WATCOM/binl64:$$PATH

VERSION := $(shell cat VERSION)

CC     = wcc
CFLAGS = -q -zq -zl -zld -x -ms -0 -os -s -bt=dos -wx -we \
         -I$(LIBC16_DIR)/include '-DVERSION="$(VERSION)"'

# Sources shared by the DOS and host builds, plus each one's OS layer.
COMMON  := z16 mem vm obj text io screen save
DOS_SRC := $(COMMON) os_dos
HOST_SRC := $(COMMON) os_host
HDRS    := $(wildcard src/*.h)
OBJS    := $(DOS_SRC:%=build/obj/%.obj)

z16.exe: $(OBJS) $(LIBC16) $(TOOLS_ENV)
	$(WATCOM_ENV) && wlink option quiet, nodefaultlibs, map=z16.map \
	  option stack=6144 \
	  format dos name $@ $(OBJS:%=file %) library $(LIBC16)

build/obj/%.obj: src/%.c $(HDRS) VERSION $(LIBC16) $(TOOLS_ENV)
	@mkdir -p build/obj
	$(WATCOM_ENV) && $(CC) $(CFLAGS) -fo=$@ $<

# Test helper: run a program with little conventional memory free.
build/eat.exe: tests/eat.c $(LIBC16) $(TOOLS_ENV)
	@mkdir -p build/obj
	$(WATCOM_ENV) && $(CC) $(CFLAGS) -fo=build/obj/eat.obj tests/eat.c && \
	  wlink option quiet, nodefaultlibs format dos name $@ \
	  file build/obj/eat.obj library $(LIBC16)

# The pinned libc16 release (scripts/fetch-libc16). A LIBC16_ROOT given
# on the command line must already be built.
ifeq ($(LIBC16_ROOT),build/libc16)
$(LIBC16): scripts/fetch-libc16
	scripts/fetch-libc16 $(LIBC16_ROOT)
endif

# The Open Watcom snapshot libc16 names, as shell assignments.
$(TOOLS_ENV): $(LIBC16)
	mkdir -p build
	watcom=$$(sh $(LIBC16_DIR)/tools/fetch-watcom $(CURDIR)/build/tools) \
	  && printf 'WATCOM=%s\nexport WATCOM\n' "$$watcom" > $@

# Host build of the same interpreter, for fast VM tests (tests/host.sh).
HOSTCC     ?= cc
HOSTCFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter
build/host/z16: $(HOST_SRC:%=src/%.c) $(HDRS) VERSION
	@mkdir -p build/host
	$(HOSTCC) $(HOSTCFLAGS) -DZ16_HOST '-DVERSION="$(VERSION)"' -o $@ \
	  $(HOST_SRC:%=src/%.c)

host: build/host/z16

# Third-party stories the tests play, pinned by SHA-256.
fixtures:
	scripts/fetch-fixtures build/fixtures

test: z16.exe build/eat.exe fixtures
	sh tests/run.sh $(CURDIR)/z16.exe

test-host: build/host/z16 fixtures
	sh tests/host.sh $(CURDIR)/build/host/z16

clean:
	rm -f *.o *.obj *.err *.map z16.exe
	rm -rf build/obj build/host

.PHONY: host fixtures test test-host clean
