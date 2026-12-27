# core-cpp: agent guidelines

Tripwires and pointers. The reasoning behind each rule lives in the file it points to; read that
file before changing code in its area.

## What this repository is

The shared C++23 foundation of the Contour Terminal projects, in namespace `core`, one namespace
per directory under `src/core/`. It replaces copies of the same code in contour, endo,
fastcached and tuidu, and merges contour's and fastcached's coroutine and networking designs.
The design is [the spec](docs/superpowers/specs/2026-09-18-core-cpp-design.md); the order of work
is [the plan](docs/superpowers/plans/2026-09-18-core-cpp.md).

| Module | Namespace | Targets | Depends on |
|---|---|---|---|
| base | `core` | `core::base` | Threads |
| log | `core::log` | `core::log` | base |
| cli | `core::cli` | `core::cli` | base, log |
| codec | `core::codec` | `core::codec` | base |
| text | `core::text` | `core::text` (`CORE_CPP_WITH_TEXT`, native only) | base, libunicode |
| platform | `core::platform` | `core::platform_winsock`, `core::platform` | base, log |
| async | `core::async` | `core::async` (headers, and two sources for thread-local state) | Threads |
| net | `core::net` | `core::net_types`, `core::net_datagram`, `core::net`, `core::net_tls` | base, `platform_winsock` (`net_datagram`); + async, platform |
| fs | `core::fs` | `core::fs` (`CORE_CPP_WITH_FS`, native only) | base, log, async, platform |
| http | `core::http` | `core::http` (`CORE_CPP_WITH_HTTP`, native only) | base, async, net |
| tui | `core::tui` | `core::tui_output`, `core::tui_core`, `core::tui` | base (leaf); + tui_output, libunicode (headless `tui_core`); + platform, async, net (`tui`) |
| testing | `core::testing` | `core::testing`, `core::testing_dialogs`, `core::testing_main` | base; log and Catch2 for `testing_main` |

Every module exists. `Generator` is in base (Task A5b: it needs only std, and
`core::async::Generator` would read as an asynchronous, `co_await`-able stream); `async` has
`StopToken`, `Task`, the combinators and -- since Task B1 merged fastcached's async design into it
-- `ParkedWork`, `IExecutor`, `ResumeOn`, `ThreadPoolExecutor`, `AsyncQueue`, `DetachedTask` and
`syncRun`; `net` is contour's `EventSource` design (Task A6), native only but for the header-only
`net_types`; and `tui` is endo's terminal UI (Task A7), native only, with `tui_output` split off as
a leaf that links base alone. Task B12 composed the TUI runtime on `core::net::EventLoop`, which
is why the `tui` row lists `net`; `tui_output` still links base alone, which is the point of the
split. Phase B is complete: the networking half of the merge landed in `net` (Tasks B6 to B11). The module DAG is the
table in `cmake/CoreCppModules.cmake`, and configure refuses a link it does not list. `fs` (the
descriptor-relative file system), `http` (HTTP/1.1 client and server) and `text` (IDNA domain names,
on libunicode) are native only, and each has an option (`CORE_CPP_WITH_FS`, `CORE_CPP_WITH_HTTP`,
`CORE_CPP_WITH_TEXT`), which a vendored copy without the module's directory sets OFF.

Consumers: contour (vendored), endo, fastcached, tuidu, Lightweight's `dbtool`, morph (CPM). Who
links what, and where each keeps its pin: [`.agent/reference/consumers.md`](.agent/reference/consumers.md).
The annotated tree: [`.agent/reference/source-map.md`](.agent/reference/source-map.md). Which
upstream file and SHA every imported file came from:
[`.agent/reference/provenance.md`](.agent/reference/provenance.md).

## Library rules

core-cpp lives inside other people's builds. Details: [`.agent/rules/library-hygiene.md`](.agent/rules/library-hygiene.md).

- **No global CMake state** outside `cmake/CoreCppTopLevel.cmake`, which is included only when
  core-cpp is top-level. No PUBLIC or INTERFACE flag, ever.
- **Every option and cache variable is `CORE_CPP_`, every function `core_cpp_`.** The fastcached
  compiler-cache module is the one exemption, by path.
- **Namespace = directory.** An include across modules is an edge of the module table, or it is
  a layering violation.
- **Public API = the module's `FILE_SET HEADERS`**, and a change to it is a CHANGELOG entry.
- **Grep the consumers before changing a public signature**: contour, endo, fastcached, tuidu,
  Lightweight's `dbtool`, morph. The pull request's "Consumer impact" says what each must change.
- **No new dependency** without an option that gates it, a row in
  `cmake/CoreCppDependencies.cmake`, a fetch-or-system classification and a CHANGELOG entry.
- **Never edit a vendored copy downstream**: fix here, release, re-vendor.
- **No consumer-specific concept enters core-cpp.**
- **The WebAssembly subset stays single-thread safe**: no `std::thread`, no blocking wait, no
  `Threads::Threads`, nothing newer than libc++ 17 (emsdk 3.1.56) without a feature-test macro.
- **The compiler cache is pace-cc when it answers** (`cmake/portable/CompileCache.cmake`,
  verbatim from Pace, formerly fastcached, never edited here). Never set `USE_COMPILER_CACHE=OFF` locally except
  for coverage.

## The rulebook

`.agent/rules/` holds the load-bearing constraints. **Every rule there has already been a bug**,
usually a silent one. The bullets below are tripwires, not summaries. Link these files as plain
markdown, never with an `@` import, or every session loads all of them.

- **[`rules/cpp-guidelines.md`](.agent/rules/cpp-guidelines.md)**: the canonical C++ rules. No
  C-style `for`, no `NOLINT`, no diagnostic pragma, no raw owning pointer, no `k`/`g_` prefix;
  coroutine parameters by value; format and tidy at the pinned 22.1.8, never `-i` with another.
- **[`rules/design-principles.md`](.agent/rules/design-principles.md)**: inject every ambient
  resource; a constructed object is usable; behaviour is a table; fallible is `std::expected`;
  no `bool` in an API where an `enum class` says what it means.
- **[`rules/library-hygiene.md`](.agent/rules/library-hygiene.md)**: the library rules above,
  the graduation rule, SemVer with 0.x breaks recorded under Breaking.
- **[`rules/build-and-toolchain.md`](.agent/rules/build-and-toolchain.md)**: `build.ninja`, not
  `CMakeCache.txt`, shows the launcher; with a fastcache-cc older than fastcached ca8dfc32,
  rebuild `clangcl-*` trees with `--clean-first` after a header edit
  ([fastcached#1531](https://github.com/LASTRADA-Software/fastcached/issues/1531));
  `CORE_CPP_WERROR` decides fatality, not which warnings exist; a gate that does not report reads
  as passed.
- **[`rules/testing.md`](.agent/rules/testing.md)**: exit 77 means all skipped; every wait is
  bounded and says what it waited for; `SKIP`, never `SUCCEED`, where a case could not run; a
  `REQUIRE` above a stop turns a red into a hang; assert what distinguishes; await into a local,
  never inside an assertion (GCC evaluates it twice).
- **[`rules/async-and-net.md`](.agent/rules/async-and-net.md)**: backends dispatch, the loop
  resumes; a loop-owned object dies on the loop's thread; a loop frees only what nothing else
  owns; one read and one write operation per socket; `close()` touches no member after completing;
  only a closed or dead listener ends an accept loop (`AcceptErrorPolicy`), and its backoff races
  `closeToken()`; a profiling zone never spans `co_await`.
- **[`rules/platform.md`](.agent/rules/platform.md)**: an OS difference is an injected
  implementation, never an `#ifdef` in logic; no `<Windows.h>` in a public header.
- **[`rules/tui.md`](.agent/rules/tui.md)**: `core::tui_output` depends on base only; every byte
  goes through `writeToDestination`.

How-tos: [`.agent/guides/`](.agent/guides/) (team runs, Tracy, consumer migration, releasing).

## Design principles

Dependency injection by constructor; configuration fixed at construction; data-driven tables;
`std::expected` with monadic chaining for every recoverable error (exceptions only for
unrecoverable conditions and `core::async::OperationCancelled`);
`enum class` over `bool`; RAII for every handle. Details:
[`.agent/rules/design-principles.md`](.agent/rules/design-principles.md).

## C++ coding guidelines

C++23 with extensions off; types `CamelCase`, everything else `camelBack`, private members
`_camelBack`, constants `CamelCase` with no prefix; `// SPDX-License-Identifier: Apache-2.0` on
line one; `.hpp` with `#pragma once`, self-contained; `[[nodiscard]]` where ignoring a result is
a bug; Doxygen `///` on public API; zero warnings. The canonical text:
[`.agent/rules/cpp-guidelines.md`](.agent/rules/cpp-guidelines.md).

## Building

| Host | Debug | Release | More |
|---|---|---|---|
| Linux | `clang-debug`, `gcc-debug` | `clang-release`, `gcc-release` | `clang-asan-ubsan`, `clang-tsan`, `clang-tidy`, `clang-coverage`, `clang-tracy` |
| macOS | `appleclang-debug` | `appleclang-release` | the `clang-*` presets with Homebrew LLVM |
| Windows (VS dev shell) | `cl-debug`, `clangcl-debug` | `cl-release`, `clangcl-release` | `cl-debug-asan`, `cl-release-tls`; `cl-release-arm64` from an arm64 shell |
| any, with `EMSDK` set | | `emscripten` | tests run under node |

`cmake --preset <p> && cmake --build --preset <p> && ctest --preset <p>`, or
`cmake --workflow --preset ci-<p>`. Trees live in `out/build/<preset>`.

**This table and what CI runs are two different lists, and only one of them is checked by a
machine.** Every visible preset must be named by a workflow, or allowlisted with a written reason
in `scripts/check-preset-coverage.py`; `core-cpp.preset-coverage` refuses both a preset no job
runs and an allowlist entry that has gone stale. It exists because three presets here were run by
nothing — `gcc-debug`, `clangcl-debug`, and `appleclang-debug`, which was the only Debug
configuration macOS had, so all 30 runtime assertions in `src/core` were compiled out of every
macOS job, 19 of them in the shared event loop. A
configuration absent from CI does not fail there; it is simply not present, and an absent gate
reads exactly like a passing one. **So a gate list is counted against the union of this file's
workflow checklist and whatever a task's own brief adds, read at the moment of counting** — a
dispatch may add gates, and nothing else tells a lane the two lists differ.

## Testing

Tests sit next to their sources (`Foo_test.cpp`) and are registered with `core_cpp_add_test`.
**A module has as many test binaries as it has things to link**, not one — count them rather than
assume; [`rules/testing.md`](.agent/rules/testing.md) is canonical on when a second one is owed.
Exit codes: 0 pass, 1 failure, 77 all
skipped, 2 nothing ran. Labels: `core-cpp`, the module, `hygiene`, `canary`, `loopback`,
`no-tsan`, `tree-level`. `ctest -L hygiene` runs the checks over the tree and the build contract,
and still runs every one of them: **`tree-level` marks the checks whose input is the source tree, so
their answer cannot differ between platforms.** CI's per-job `ctest` excludes that label and the
`style` job runs exactly those, once — before it, one violated provenance row reported as 22 failed
jobs out of 24, which buries the leg that has a real platform bug. Adding a `tree-level` check means
adding a `style` step for it, or it runs nowhere in CI — `core-cpp.tree-level-coverage` refuses
that in both directions, so the obligation is enforced rather than remembered, and the same shape
governs presets (see Building).

## Documentation

Factual, no marketing: what the code does, its limits and its current state. The site is
`mkdocs.yml` plus `docs/` **and three files that live outside it**: `CHANGELOG.md`,
`CONTRIBUTING.md` and `.agent/rules/cpp-guidelines.md` are each rendered as a page by a one-line
`--8<--` snippet, so editing one of them edits the site without touching `docs/`.
`mkdocs build --strict` must pass, and CI deploys it with the Doxygen
API reference to <https://contour-terminal.github.io/core-cpp/>.

## Releasing

The tag equals `project(VERSION)`, and `CHANGELOG.md` has its section; the release workflow
refuses otherwise. Use the `/draft-release` skill, then `/publish-release`. Details:
[`.agent/guides/releasing.md`](.agent/guides/releasing.md).

## Workflow checklist

1. `python scripts/clang-format.py --all --check` (the pinned clang-format), and
   `python scripts/python-style.py --all --check` if any Python changed (the pinned ruff: format
   and lint). Both refuse a bare run; pass the paths you touched, or `--all`.
2. The `clang-tidy` preset (the pinned clang-tidy), clean.
3. `clang-debug`, then `gcc-release`; on Windows `cl-debug` and `clangcl-release`
   (`--clean-first` on a cache-populated clang-cl tree if fastcache-cc predates fastcached
   ca8dfc32).
4. `mkdocs build --strict`, unconditionally. Not because every change touches the site, but because
   it costs under a second while the condition it replaces -- *did I touch one of the three
   snippet-included files outside `docs/`?* -- cannot be evaluated without reading `mkdocs.yml`.
5. A CHANGELOG entry under `[Unreleased]` for anything a reader of the release notes would care
   about: a public API change, a new option or gate, a behaviour change, a fixed defect. A
   test-only commit, an internal comment or a rulebook edit earns none -- and a checklist step that
   is visibly not followed stops being read as a step.
6. "Consumer impact" in the pull request body.
