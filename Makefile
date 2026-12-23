CC = gcc

PREFIX ?= /usr
TRIPLET ?= $(shell $(CC) -dumpmachine)
LIBDIR ?= $(PREFIX)/lib/$(TRIPLET)
INCLUDEDIR ?= $(PREFIX)/include
DATADIR ?= $(PREFIX)/share/organicmaps/data

OM = submodules/organicmaps
VERSION = 1.0.0
SONAME = liborganicmaps.so.1
LIB = liborganicmaps.so.$(VERSION)

.PHONY: all submodules configure clean install uninstall

all: configure
	cmake --build out $(filter -j%,$(MAKEFLAGS)) --target organicmaps

submodules:
	git -c safe.directory='*' -C $(OM) submodule update --init --recursive --depth 1

configure: submodules
	cmake -S $(OM) -B out -G Ninja \
		-DCMAKE_PROJECT_omim_INCLUDE="$(CURDIR)/organicmaps.cmake" \
		-DLIBORGANICMAPS_VERSION=$(VERSION) \
		-DBUILD_TESTING=OFF \
		-DSKIP_QT_GUI=ON \
		-DBUILD_DEV_SANDBOX=OFF \
		-DCMAKE_BUILD_TYPE=Release \
		$(CMAKE_ARGS)

install: all
	install -Dm755 out/$(LIB) "$(DESTDIR)$(LIBDIR)/$(LIB)"
	ln -sfn $(LIB) "$(DESTDIR)$(LIBDIR)/$(SONAME)"
	ln -sfn $(SONAME) "$(DESTDIR)$(LIBDIR)/liborganicmaps.so"
	install -Dm644 include/organicmaps.h "$(DESTDIR)$(INCLUDEDIR)/organicmaps.h"
	sed -e 's|@PREFIX@|$(PREFIX)|g' \
		-e 's|@LIBDIR@|$(LIBDIR)|g' \
		-e 's|@INCLUDEDIR@|$(INCLUDEDIR)|g' \
		-e 's|@VERSION@|$(VERSION)|g' \
		organicmaps.pc.in > out/liborganicmaps.pc
	install -Dm644 out/liborganicmaps.pc "$(DESTDIR)$(LIBDIR)/pkgconfig/liborganicmaps.pc"
	install -d "$(DESTDIR)$(DATADIR)"
	cp -a $(OM)/data/. "$(DESTDIR)$(DATADIR)/"

uninstall:
	rm -f "$(DESTDIR)$(LIBDIR)/$(LIB)"
	rm -f "$(DESTDIR)$(LIBDIR)/$(SONAME)"
	rm -f "$(DESTDIR)$(LIBDIR)/liborganicmaps.so"
	rm -f "$(DESTDIR)$(LIBDIR)/pkgconfig/liborganicmaps.pc"
	rm -f "$(DESTDIR)$(INCLUDEDIR)/organicmaps.h"
	rm -rf "$(DESTDIR)$(DATADIR)"

clean:
	rm -rf out
