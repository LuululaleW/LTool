Lua 5.4.7 — vendored library source for Libtool (Android NDK)
================================================================

Version : Lua 5.4.7
Source  : https://www.lua.org/ftp/lua-5.4.7.tar.gz
SHA-256 (tarball, downloaded 29 Nov 2026): 9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30
License : MIT (see lua.h / COPYRIGHT inside the tarball; keep the
          copyright notice in lua.h — do NOT strip it)
Vendored: 29 Nov 2026, into app/src/main/jni/lua/src/

What is included
----------------
All 32 library .c files + 27 headers from lua-5.4.7/src:
  lapi, lauxlib, lbaselib, lcode, lcorolib, lctype, ldblib, ldebug,
  ldo, ldump, lfunc, lgc, linit, liolib, llex, lmathlib, lmem,
  loadlib, lobject, lopcodes, loslib, lparser, lstate, lstring,
  lstrlib, ltable, ltablib, ltm, lundump, lutf8lib, lvm, lzio
  (+ lua.h, luaconf.h, lualib.h and all internal *.h)

Files DELIBERATELY REMOVED (do not re-add them)
-----------------------------------------------
  lua.c   — the standalone `lua` interpreter (has main()); NOT a library.
  luac.c  — the standalone `luac` bytecode compiler (has main()).
  Makefile, test files (lua-5.4.7/src/test/*) and docs — build/test only.
  lua.hpp — C++ wrapper header, not copied (LuaRunner uses the C API).

Build flags (see CMake snippet in notes-c.txt)
---------------------------------------------
  * Compile the 32 .c files as C (they are C89/C99; the NDK compiles
    them fine as C). Do NOT compile them as C++.
  * -DLUA_USE_POSIX (or -DLUA_USE_LINUX, which implies POSIX + more):
    enables popen/system, isatty, etc. via luaconf.h. On Android the
    Bionic libc provides the POSIX bits used; if the NDK rejects a
    symbol, drop to plain -DLUA_USE_POSIX first, then to no define
    (core Lua works without it; os.execute/io.popen just disappear).
  * -DLUA_USE_ANDROID is NOT a real Lua define — do not use it.
  * lua_State is NOT thread-safe: only ever touch it from ONE thread
    (Libtool calls LuaRunner from the ImGui draw thread only).
  * loadlib.c uses dlopen() — link dl (on NDK r25+ dl is in libc,
    no extra lib needed). Lua scripts must NOT require() native .so
    modules unless the user supplies them; require() of pure-Lua
    modules works from the script directory.

Size note
---------
  Vendored tree is ~936 KB on disk. It adds roughly ~300-400 KB to
  libTool.so (release, stripped). This is the price of a real Lua
  interpreter; there is no smaller official option.

Upgrading
---------
  Newer patch releases exist (5.4.8 / 5.4.9 were listed on lua.org
  at vendoring time). To upgrade: download the new tarball, replace
  src/*.c + src/*.h, re-delete lua.c/luac.c, and re-check that the
  .c file list in CMakeLists.txt still matches (new files are rare
  in patch releases, but verify).
