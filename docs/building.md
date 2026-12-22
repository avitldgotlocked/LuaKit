# Building, installing and using LuaKit

## Requirements

- A C99 compiler: GCC or Clang on Linux and other POSIX systems, MinGW-w64 GCC on Windows
  (see [Windows](#windows)).
- CMake 3.16 or newer.
- Lua 5.4 or 5.5, installed with its development files or compiled into LuaKit from
  Lua's sources (the default on Windows). LuaKit refuses to compile against older
  versions.

LuaKit needs nothing else besides the C library.

## Finding Lua

The first that applies is used:

| How | When |
|---|---|
| `-DLUAKIT_LUA_TARGET=<target>` | The application already builds or imports Lua as a CMake target, and LuaKit should use exactly that one. A program must never contain two copies of Lua. |
| `-DLUAKIT_LUA_SOURCE=<dir>` | Compile Lua into LuaKit from a source tree (an unpacked `lua-5.x.y` directory, or its `src/`). |
| `-DLUAKIT_LUA_DIR=/opt/lua-5.4.9` | A Lua built from source with `make install`, which leaves `include/lua.h` and `lib/liblua.a` but no pkg-config file. |
| `-DLUAKIT_LUA_FETCH=ON` (default on Windows) | Download Lua 5.5.1 from lua.org at configure time, check its SHA-256, and compile it into LuaKit. `LUAKIT_LUA_URL` and `LUAKIT_LUA_SHA256` choose another release. |
| pkg-config (default elsewhere) | Distribution packages. The first of `lua` (>= 5.4), `lua5.5`, `lua5.4`, `lua-5.5`, `lua-5.4` found is used. |

LuaKit links Lua the way it gets it: dynamically with a distribution's `liblua.so`,
statically with a source build's `liblua.a`, and statically, as part of the build, when
Lua is compiled in. A compiled-in Lua is a library of its own (`libluakit_lua.a`) next to
`libluakit.a`, and the `LuaKit::LuaKit` target brings it along.

Lua is a public dependency, because LuaKit's headers include `lua.h` and `lauxlib.h`
(applications write bindings with Lua's C API). CMake consumers get Lua's include
directory and library through the `LuaKit::LuaKit` target automatically, and pkg-config
consumers through `luakit.pc`.

`luakit_lua_version()` reports which Lua a binary was built with.

## Standalone build

```
cmake -S . -B build
cmake --build build
```

or, with the Makefile wrapper (silk and spider style):

```
make                      # configure build/ once, then build
sudo make install         # into PREFIX (default /usr/local)

make LUA_DIR=/opt/lua-5.4.9 BUILD=build-5.4   # against another Lua, separately
make SHARED=1             # a shared libluakit.so
```

### Release archives

```
make dist                 # luakit-1.0.1.tar.gz from HEAD, and its SHA-256
make dist REF=v1.0.1      # from a tag
```

`make dist` packs the committed tree (`git archive`, so uncommitted and ignored files
aren't included) into `luakit-<version>.tar.gz`, compressed without a timestamp. The
same commit always gives the same bytes and the same checksum, so the archive can be
attached to a release and pinned with `URL_HASH`:

```cmake
FetchContent_Declare(LuaKit
  URL https://<your forge>/luakit/releases/download/v1.0.1/luakit-1.0.1.tar.gz
  URL_HASH SHA256=<the sum make dist printed>)
```

The automatic archives a forge generates for a tag can change when the forge updates its
compressor, which breaks pinned hashes; an attached file never changes.

### Options

| CMake option | Default | Meaning |
|---|---|---|
| `LUAKIT_SHARED` | `OFF` | Build `libluakit.so` (soname `libluakit.so.1`) instead of `libluakit.a`. Only the public API is exported. |
| `LUAKIT_INSTALL` | `ON` when top-level | Install rules (headers, library, CMake package, `luakit.pc`) |
| `LUAKIT_LUA_TARGET` | empty | Use this existing CMake target as Lua |
| `LUAKIT_LUA_SOURCE` | empty | Compile Lua in from this source tree |
| `LUAKIT_LUA_DIR` | empty | Use the Lua under this prefix instead of pkg-config |
| `LUAKIT_LUA_FETCH` | `ON` on Windows, else `OFF` | Download Lua and compile it in |
| `LUAKIT_LUA_URL`, `LUAKIT_LUA_SHA256` | Lua 5.5.1 | The archive `LUAKIT_LUA_FETCH` downloads, and its checksum |

When LuaKit is a subproject (`add_subdirectory`, FetchContent), its install rules are
off. The application gets a static library linked into its own binary, and nothing of
LuaKit needs to be installed or shipped.

A shared LuaKit needs Lua as a separate library (pkg-config, `LUAKIT_LUA_DIR`, or a
shared `LUAKIT_LUA_TARGET`). It can't contain Lua itself, because the application links
Lua too for its bindings, and two copies of Lua in one program corrupt Lua's data. The
build refuses that combination. A source-built static `liblua.a` usually isn't
position-independent, so use the distribution's Lua for shared builds on Linux.

## Windows

LuaKit builds and runs on Windows with MinGW-w64. The test suite was run as Windows
programs (built with Fedora's MinGW-w64 GCC, run under Wine), static and as a DLL. MSVC
should work too; the code has MSVC branches, but no MSVC build has been tested yet.

### Lua on Windows

By default a Windows build downloads Lua 5.5.1 and compiles it into LuaKit, so there's
no `lua55.dll` to find, match or ship. An application that fetches LuaKit gets
Lua with it:

```cmake
include(FetchContent)
FetchContent_Declare(LuaKit GIT_REPOSITORY <url of your LuaKit repository> GIT_TAG v1.0.1)
FetchContent_MakeAvailable(LuaKit)
target_link_libraries(spider PRIVATE LuaKit::LuaKit)
```

The resulting program depends on no DLL for LuaKit or Lua; only `KERNEL32.dll` and the C
runtime remain. To build offline, unpack Lua somewhere and pass
`-DLUAKIT_LUA_SOURCE=<dir>`. If the application builds Lua itself, it passes its target
with `-DLUAKIT_LUA_TARGET=<target>` instead.

### UTF-8 paths

Windows' C library takes file names in the legacy code page, so on a plain Windows build a configuration at `C:\Users\Jürgen\AppData\...` can't be opened.
LuaKit fixes this for paths in UTF-8, the encoding Lua strings normally use:

- Everything LuaKit loads itself (`luakit_run_file`, configuration, themes, plugin
  directories, metadata and entry files) opens files through the Unicode API. This
  holds whichever way Lua was provided.
- When LuaKit compiles Lua in (`LUAKIT_LUA_FETCH` or `LUAKIT_LUA_SOURCE`), Lua's own
  functions get the same treatment: `dofile`, `loadfile`, `require` (`package.path`),
  `io.open`, `io.lines`, `io.popen`, `os.remove`, `os.rename`, `os.execute`, `os.getenv`,
  and loading C modules. Lua's sources aren't modified; LuaKit compiles them with a small
  header that redirects these calls.
- With a Lua from elsewhere (`LUAKIT_LUA_DIR`, `LUAKIT_LUA_TARGET`), Lua's own functions
  keep the legacy behavior.

A path that isn't valid UTF-8 is passed to the legacy function unchanged, so existing
code page paths still work.

### Shipping

With the default static build, an installer (NSIS via CPack, for example) ships the
program and the application's own files, and nothing of LuaKit or Lua.
User files belong in `%APPDATA%\<app>\`, which is where the UTF-8 path handling
matters.

### Compiled C modules

Lua libraries written in C (`.dll`) expect to link against a separate Lua DLL. With Lua compiled into the program they won't load. Pure Lua modules
work normally. An application that needs C modules builds Lua as a DLL itself and
passes it with `LUAKIT_LUA_TARGET` (and probably `LUAKIT_SHARED`).

### A LuaKit DLL

A shared build (`-DLUAKIT_SHARED=ON`) exports exactly the public API and needs Lua as a
DLL as well (see above). Applications using it get `LUAKIT_DLL` defined by the CMake
target. Without CMake, define it yourself.

## Using LuaKit from an application

Every way gives the same target, `LuaKit::LuaKit`:

```cmake
target_link_libraries(myapp PRIVATE LuaKit::LuaKit)
```

### FetchContent

```cmake
include(FetchContent)
FetchContent_Declare(LuaKit
  GIT_REPOSITORY <url of your LuaKit repository>
  GIT_TAG v1.0.1)
FetchContent_MakeAvailable(LuaKit)

target_link_libraries(myapp PRIVATE LuaKit::LuaKit)
```

### add_subdirectory (a vendored copy or a submodule)

```cmake
add_subdirectory(third_party/luakit)
target_link_libraries(myapp PRIVATE LuaKit::LuaKit)
```

Pass `-DLUAKIT_LUA_DIR=...` to the application's configure step if Lua has no pkg-config
file.

### An installed LuaKit (find_package)

```
cmake -S luakit -B luakit/build -DCMAKE_INSTALL_PREFIX=/usr/local
cmake --build luakit/build
sudo cmake --install luakit/build
```

```cmake
find_package(LuaKit 1.0 REQUIRED)   # SameMajorVersion: any 1.x satisfies 1.0
target_link_libraries(myapp PRIVATE LuaKit::LuaKit)
```

The package finds the same Lua LuaKit was built with.

### pkg-config (Makefile projects such as lwm)

```make
CFLAGS += $(shell pkg-config --cflags luakit)
LDLIBS += $(shell pkg-config --libs luakit)
```

### What gets installed

```
include/luakit/*.h                    the public headers (luakit.h includes them all)
include/luakit/lua/*.h                Lua's headers, when Lua was compiled in
lib/libluakit.a                       or libluakit.so.1.0.1 with its links
lib/libluakit_lua.a                   Lua, when it was compiled in
lib/cmake/LuaKit/                     LuaKitConfig.cmake, ...ConfigVersion.cmake, targets
lib/pkgconfig/luakit.pc
```

`sudo make uninstall` removes exactly what `make install` installed.
