# Convenience wrapper around CMake, so the usual make commands work:
#
#   make                  configure (first time) and build into build/
#   sudo make install     install to $(PREFIX) (default /usr/local)
#   sudo make uninstall   remove what `make install` installed
#   make clean            remove compiled objects
#   make distclean        remove build/ entirely
#   make dist             luakit-VERSION.tar.gz from git (REF=v1.0.1, default HEAD), and
#                         its SHA-256: attach that file to the release, so its checksum
#                         never changes
#
# LUA_DIR=/opt/lua-5.4.9 builds against a Lua prefix without pkg-config; give it its own
# BUILD directory, e.g. `make LUA_DIR=/opt/lua-5.4.9 BUILD=build-5.4`.
# SHARED=1 builds a shared libluakit.so instead of the static library.

PREFIX ?= /usr/local
BUILD_TYPE ?= Release
BUILD ?= build
LUA_DIR ?=
SHARED ?= 0
REF ?= HEAD
VERSION := $(shell sed -n 's/^\#define LUAKIT_VERSION_STRING "\(.*\)"/\1/p' include/luakit/core.h)
JOBS ?= $(shell nproc 2>/dev/null || echo 4)

.PHONY: all install uninstall clean distclean dist

CONFIGURE = cmake -S . -B $(BUILD) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) -DCMAKE_INSTALL_PREFIX=$(PREFIX) \
	-DLUAKIT_LUA_DIR=$(LUA_DIR) -DLUAKIT_SHARED=$(if $(filter 1,$(SHARED)),ON,OFF)
VARS = $(BUILD_TYPE)|$(PREFIX)|$(LUA_DIR)|$(SHARED)

all:
	@if [ ! -f $(BUILD)/CMakeCache.txt ] || [ "$$(cat $(BUILD)/.make-vars 2>/dev/null)" != "$(VARS)" ]; then \
		$(CONFIGURE) && echo "$(VARS)" > $(BUILD)/.make-vars; fi
	cmake --build $(BUILD) -j $(JOBS)

install: all
	cmake --install $(BUILD)

uninstall:
	@test -f $(BUILD)/install_manifest.txt || { echo "nothing installed from $(BUILD)/"; exit 1; }
	sed 's|^|$(DESTDIR)|' $(BUILD)/install_manifest.txt | xargs -d '\n' rm -f

clean:
	@test -d $(BUILD) && cmake --build $(BUILD) --target clean || true

distclean:
	rm -rf $(BUILD)

dist:
	git archive --format=tar --prefix=luakit-$(VERSION)/ $(REF) | gzip -n -9 > luakit-$(VERSION).tar.gz
	sha256sum luakit-$(VERSION).tar.gz
