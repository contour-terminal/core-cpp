# Options

Every option core-cpp declares is `CORE_CPP_`-prefixed, and all of them are in
[`cmake/CoreCppOptions.cmake`](https://github.com/contour-terminal/core-cpp/blob/master/cmake/CoreCppOptions.cmake).
A parent project sets one as a normal variable before adding core-cpp, or in CPM's `OPTIONS`;
core-cpp never writes to the parent's cache.

## core-cpp's options

| Option | Default | Effect |
|---|---|---|
| `CORE_CPP_TESTING` | ON when top-level | Build core-cpp's own tests. Forces `CORE_CPP_CATCH2_MAIN` on |
| `CORE_CPP_CATCH2_MAIN` | `CORE_CPP_TESTING` | Build `core::testing_main`, the Catch2 `main()` with core-cpp's exit-code contract (needs Catch2) |
| `CORE_CPP_BUILD_EXAMPLES` | ON when top-level | Build the examples |
| `CORE_CPP_INSTALL` | ON when top-level | Install core-cpp's targets and export them as the CMake package `core-cpp` ([Installing](install.md)). A parent whose own export links core-cpp's targets turns it on |
| `CORE_CPP_FETCH_DEPS` | ON | Fetch a dependency with CPM when neither the parent project nor `find_package` provides it. OFF stops the configure instead, naming the option that needed it |
| `CORE_CPP_WITH_TUI` | ON | Build `core::tui`, which needs libunicode. Forces `CORE_CPP_WITH_TUI_CORE` and `CORE_CPP_WITH_TUI_OUTPUT` on |
| `CORE_CPP_WITH_TUI_OUTPUT` | `CORE_CPP_WITH_TUI`, on a first configure | Build `core::tui_output`, the styled-output leaf that links `core::base` alone. On with `CORE_CPP_WITH_TUI` off builds the leaf by itself, and fetches no libunicode. The default is taken once, when the cache entry is created: turning `CORE_CPP_WITH_TUI` off in an existing build tree leaves this on |
| `CORE_CPP_WITH_TUI_CORE` | `CORE_CPP_WITH_TUI`, on a first configure | Build `core::tui_core`, the headless TUI (no terminal, no event loop), which needs libunicode. Forced on by `CORE_CPP_WITH_TUI`; forces `CORE_CPP_WITH_TUI_OUTPUT` on |
| `CORE_CPP_WITH_IMAGES` | ON, when `CORE_CPP_WITH_TUI` is | Decode images in `core::tui` (stb_image) |
| `CORE_CPP_WITH_TLS` | OFF | Build `core::net_tls` (OpenSSL, from the system) |
| `CORE_CPP_WITH_TEXT` | ON when top-level | Build `core::text`, IDNA domain names, which needs libunicode (fetched unless found). Native only: under Emscripten and WASI it is off |
| `CORE_CPP_WITH_FS` | ON | Build `core::fs`, the descriptor-relative file system. Native only: under Emscripten and WASI the module is skipped |
| `CORE_CPP_WITH_HTTP` | ON | Build `core::http`, HTTP/1.1 messages and framing. Native only: under Emscripten and WASI the module is skipped |
| `CORE_CPP_WITH_SYSTEMD` | ON | Linux only: notify of system sleep/wake through logind (`libsystemd`, found with pkg-config and linked by value). A configure without its development files stops, naming this option; OFF builds without it and `makeNativeSystemPowerMonitor()` reports `NotImplemented` |
| `CORE_CPP_WITH_TRACY` | OFF | Instrument core-cpp for the Tracy profiler |
| `CORE_CPP_PEDANTIC` | ON when top-level | Compile core-cpp's targets with the pedantic warning set |
| `CORE_CPP_WERROR` | OFF (every preset sets ON) | Treat warnings in core-cpp's targets as errors |
| `CORE_CPP_CLANG_TIDY` | OFF | Run clang-tidy on core-cpp's targets. OFF also clears a `CXX_CLANG_TIDY` they would inherit |
| `CORE_CPP_CLANG_TIDY_EXE` | found on `PATH` | The clang-tidy to run; `.clang-tidy-version` pins 22.1.8 and a mismatch warns |
| `CORE_CPP_SANITIZERS` | empty | A list of `address`, `undefined`, `thread` and `leak`. Top-level builds only: as a subproject it stops the configure |
| `CORE_CPP_COVERAGE` | OFF | Instrument core-cpp's targets for coverage (source-based with clang) |
| `CORE_CPP_BUILD_SHARED` | OFF | Build the compiled modules as shared libraries (`.so`, `.dylib`, DLL) instead of static ones, so that a DLL consumer and its executable share one core-cpp, with one copy of every log registry, fail handler, default clock and per-thread executor slot. The libraries are compiled with hidden visibility and export what `CORE_<NAME>_API` marks. `core::testing` and `core::testing_main` stay static. Not available under Emscripten or WASI, and not together with `CORE_CPP_MSVC_STATIC_RUNTIME_VARIANTS`. Not `BUILD_SHARED_LIBS`: that variable is the parent's, and core-cpp's own switch keeps a parent's choice for its own libraries from changing what core-cpp is |
| `CORE_CPP_MSVC_STATIC_RUNTIME_VARIANTS` | OFF | With an MSVC-ABI compiler (cl, clang-cl), also declare a static-CRT twin of every compiled module but `core::testing_main` (whose Catch2 is built `/MD`): `core::<name>_mt`, target `core-cpp-<name>-mt`, built `/MT` (`/MTd` in Debug) and linking the other twins, for a `/MT` program in a build whose other programs link core-cpp `/MD`. The twins are `EXCLUDE_FROM_ALL`: linking `core::net_mt` builds base, log, platform and net a second time and nothing else. Anything else a twin links (OpenSSL, libunicode) is linked as given. Ignored, with one status line, by every other compiler |

"ON when top-level" means the default is `PROJECT_IS_TOP_LEVEL`: on when core-cpp is the
project being built, off when it is a subproject.

Every flag these options add is private to core-cpp's own targets.

## Under Emscripten

Only the WebAssembly subset builds, and `CORE_CPP_WITH_TUI`, `CORE_CPP_WITH_TUI_CORE`,
`CORE_CPP_WITH_TUI_OUTPUT`, `CORE_CPP_WITH_IMAGES` and `CORE_CPP_WITH_TLS` are forced off, by a normal variable that leaves the parent's cache
untouched. Without pthreads, Threads is not linked.

## Under WASI

`wasm32-wasip1` (wasi-sdk's `wasi-sdk-p1.cmake`, which names the system `WASI`) is a platform of its own:
neither POSIX nor Emscripten. Only the rows of `cmake/CoreCppModules.cmake` marked `PLATFORMS any wasi`
build -- `core::base`, `core::tui_output` and `core::tui_core` -- from their `SOURCES`, `SOURCES_WASI` and
`SOURCES_PORTABLE`; a row earns the mark once it is known to build there, and the rest are off (`cli`, for
one, asks the terminal for its width with `TIOCGWINSZ`, which WASI does not have). `CORE_CPP_WITH_TUI`,
`CORE_CPP_WITH_IMAGES` and `CORE_CPP_WITH_TLS` are forced off; `CORE_CPP_WITH_TUI_CORE` is not, so a plain
configure builds the headless TUI. Without threads (preview 1 has none), Threads is not linked, and libunicode
is configured with `LIBUNICODE_SIMD_IMPLEMENTATION none`. `core-cpp.tui-core-wasi` builds all three and
links and runs a program on them.

## Compiler-cache options (top-level builds only)

These belong to the compiler-cache module that core-cpp shares, verbatim, with Pace (formerly
fastcached), endo and tuidu, so they are deliberately unprefixed: one spelling works in every one of those
projects. They take effect only when core-cpp is the top-level project.

| Option | Default | Effect |
|---|---|---|
| `USE_COMPILER_CACHE` | ON | Use a compiler cache at all |
| `ALLOW_SCCACHE_FALLBACK` | OFF | Let sccache be selected when pace-cc is not usable |
| `PACE_ADDR` | `127.0.0.1:6674`, or the environment's | Where the pace-kv daemon answers; empty opts out of pace-cc |
| `PACE_AUTO_INSTALL` | OFF | Download pace-cc from Pace's releases when no launcher is installed |
| `PACE_AUTO_START` | OFF | Start a pace-kv daemon in the background when none answers |

## What the presets set

Every preset sets `CORE_CPP_TESTING`, `CORE_CPP_PEDANTIC` and `CORE_CPP_WERROR` on. The
sanitizer presets set `CORE_CPP_SANITIZERS`, `clang-tidy` sets `CORE_CPP_CLANG_TIDY`,
`clang-coverage` sets `CORE_CPP_COVERAGE` and turns `USE_COMPILER_CACHE` off, `clang-tracy`
sets `CORE_CPP_WITH_TRACY`, and `emscripten` sets `CORE_CPP_WITH_TUI` off. Every preset for
Linux, macOS and the BSDs (each inherits the hidden `unix` preset) and `cl-release-tls` set
`CORE_CPP_WITH_TLS`, so they build and test `core::net_tls` and need OpenSSL's development files
(see [Building](building.md#requirements)); `-DCORE_CPP_WITH_TLS=OFF` on the command line builds
without them.
