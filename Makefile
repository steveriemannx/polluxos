# PolluxOS top-level orchestration. Each upstream keeps its own build system:
#   FreeBSD base: bmake   base/freebsd-src/
#   dui/polluxdesk: CMake  userland/
# This makefile only schedules those trees and runs on FreeBSD (world/kernel
# builds require FreeBSD), so it uses the system bmake directly.

ROOT      ?= ${.CURDIR}
BUILD     ?= $(ROOT)/build
BASE      ?= $(ROOT)/base/freebsd-src
KERNCONF  ?= POLLUXOS
DESTDIR   ?= $(BUILD)/root
OBJPREFIX ?= $(BUILD)/obj
PREFIX    ?= $(BUILD)/prefix
IMG       ?= $(BUILD)/polluxos.img
JOBS      != sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 8
MWORLDS   != expr $(JOBS) \* 2

.PHONY: all fetch world kernel dui userland wayst image qemu check clean

all: image

# ---- Submodules and base patches ---------------------------------------
fetch:
	sh scripts/fetch.sh

# ---- FreeBSD base (bmake) ----------------------------------------------
# KERNCONF is copied into the base tree and patches are replayed before
# building. installworld/installkernel populate DESTDIR so image assembly has
# a complete base root; SRCCONF is passed to both phases so staged content
# matches the build configuration.
world: fetch
	cp config/KERNCONF/$(KERNCONF) $(BASE)/sys/amd64/conf/$(KERNCONF)
	sh scripts/apply-patches.sh
	env MAKEOBJDIRPREFIX=$(OBJPREFIX) SRCCONF=$(ROOT)/config/src.conf \
	    make -C $(BASE) buildworld -j$(MWORLDS)
	mkdir -p $(DESTDIR)
	env MAKEOBJDIRPREFIX=$(OBJPREFIX) SRCCONF=$(ROOT)/config/src.conf \
	    make -C $(BASE) installworld DESTDIR=$(DESTDIR)

kernel: world
	env MAKEOBJDIRPREFIX=$(OBJPREFIX) SRCCONF=$(ROOT)/config/src.conf \
	    make -C $(BASE) buildkernel KERNCONF=$(KERNCONF) -j$(JOBS)
	env MAKEOBJDIRPREFIX=$(OBJPREFIX) SRCCONF=$(ROOT)/config/src.conf \
	    make -C $(BASE) installkernel DESTDIR=$(DESTDIR) KERNCONF=$(KERNCONF)

# ---- dui / polluxdesk (CMake) ------------------------------------------
# dui needs CMake >= 4.0 while FreeBSD ports currently stop at 3.31, so prefer
# a locally built cmake installed as `cmake4`. Override with e.g.
# make CMAKE=/path/to/cmake.
#
# CMake drives its own build files with the make below. bmake is the same
# binary as make on FreeBSD (/usr/bin/make -> bmake); override it for another
# backend, e.g. make CMAKE_MAKE_PROGRAM=gmake.
CMAKE != command -v cmake4 2>/dev/null || echo cmake

# Default generator. Changing it only takes effect on a fresh build directory
# (for example rm -rf build/dui && make GENERATOR=Ninja dui).
GENERATOR ?= Unix Makefiles

# Ninja supplies its own build program and rejects CMAKE_MAKE_PROGRAM.
.if !empty(GENERATOR:M*Makefiles)
CMAKE_MAKE_PROGRAM ?= bmake
BACKEND = -DCMAKE_MAKE_PROGRAM=$(CMAKE_MAKE_PROGRAM)
.else
BACKEND =
.endif

dui:
	# DUI_OS_POLLUXOS tells dui this FreeBSD build targets the PolluxOS
	# desktop: windows default to the compositor-drawn caption bar and the
	# default theme is themes/polluxos. Tests are disabled here so the build
	# stays offline and does not fetch Catch2; run them from a separate dui
	# checkout when changing the framework or verifying a pin.
	$(CMAKE) -S userland/dui -G "$(GENERATOR)" -B $(BUILD)/dui -DCMAKE_BUILD_TYPE=Release \
	    -DDUI_ENABLE_WAYLAND=ON \
	    -DDUI_OS_POLLUXOS=ON \
	    -DDUI_BUILD_EXAMPLES=OFF \
	    -DDUI_BUILD_CEF_EXAMPLES=OFF \
	    -DDUI_BUILD_TESTS=OFF $(BACKEND)
	$(CMAKE) --build $(BUILD)/dui -j$(JOBS)
	$(CMAKE) --install $(BUILD)/dui --prefix $(PREFIX)

userland: dui wayst
	# Desktop clients use the same platform target as dui (system caption
	# bar, polluxos theme, compositor-owned shadows). Installation places
	# binaries in $(PREFIX)/bin and documentation in share/doc/polluxos.
	$(CMAKE) -S userland/polluxdesk -G "$(GENERATOR)" -B $(BUILD)/polluxdesk -DCMAKE_BUILD_TYPE=Release \
	    -DCMAKE_PREFIX_PATH=$(PREFIX) -DDUI_ROOT=$(PREFIX) \
	    -DDUI_OS_POLLUXOS=ON \
	    -DDUI_ENABLE_WAYLAND=ON $(BACKEND)
	$(CMAKE) --build $(BUILD)/polluxdesk -j$(JOBS)
	$(CMAKE) --install $(BUILD)/polluxdesk --prefix $(PREFIX)

# ---- wayst (patched terminal, GNU make) --------------------------------
# PolluxOS carries a small patch set on top of wayst: a right-click context
# menu (Copy / Paste / Select All) and a primary-selection fallback. Flags
# mirror the FreeBSD port: upstream's -fshort-enums/-flto break the fontconfig
# ABI (segfault in FcFontSetAdd).
GMAKE ?= gmake

wayst:
	$(GMAKE) -C userland/wayst window_protocol="wayland x11" -j$(JOBS)
	mkdir -p $(PREFIX)/bin
	cp userland/wayst/wayst $(PREFIX)/bin/wayst

# ---- Image and checks ---------------------------------------------------
image: kernel userland
	sh scripts/mkimage.sh

qemu: image
	sh scripts/run-qemu.sh

check:
	sh scripts/check.sh

clean:
	[ -n "$(BUILD)" ] && [ "$(BUILD)" != "/" ] || { echo "refusing to remove an empty or root build path" >&2; exit 1; }
	rm -rf "$(BUILD)"
