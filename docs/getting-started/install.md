# Installing core-cpp

core-cpp installs as the CMake package `core-cpp`. A consumer of the installed package links the
same names a source build's aliases have:

```cmake
find_package(core-cpp 0.11 CONFIG REQUIRED)
target_link_libraries(app PRIVATE core::net)
```

```sh
cmake --preset gcc-release
cmake --build --preset gcc-release
cmake --install out/build/gcc-release --prefix /usr/local --component core-cpp
```

With vcpkg, the repository's overlay port builds and installs the same package
([below](#installing-with-vcpkg-overlay-port)).

## What is installed

- Every module target this build created, as `core::<name>` (`EXPORT_NAME`; the targets are
  `core-cpp-<name>` inside the build), with its `HEADERS` file set under
  `${CMAKE_INSTALL_INCLUDEDIR}`. The generated `core/Config.hpp` is part of `core::base`'s file set.
- `core-cppConfig.cmake`, `core-cppConfigVersion.cmake`, `core-cppTargets.cmake` and
  [`MANIFEST`](#what-the-package-says-about-its-build) under
  `${CMAKE_INSTALL_LIBDIR}/cmake/core-cpp`.
- `core::testing_dialogs`' object file under `${CMAKE_INSTALL_LIBDIR}/core-cpp-objects`, which
  `core::testing_main` puts on its consumers' link line.

Every rule is in the install component `core-cpp`. `--component core-cpp` installs core-cpp and
none of the install rules of a dependency CPM fetched beside it.

**A target that links a dependency this build fetched is not installed**, because no installed
package could re-find it: that dependency is a target of this build, not one that `find_package()`
imported. Configure says so, one line per target:

```text
-- [core-cpp] install: core-cpp-tui is not installed: it links unicode, which this build fetched rather than found, ...
```

So `core::tui` is installed only by a build that found libunicode, `core::testing_main` only by one
that found Catch2, and nothing that links Tracy unless Tracy was found. A distribution packaging
core-cpp provides these through `find_package()` (`CMAKE_PREFIX_PATH`), and `CORE_CPP_FETCH_DEPS=OFF`
makes a missing one a configure error rather than a smaller install.

## Shared libraries

A build configured with `CORE_CPP_BUILD_SHARED=ON` installs shared libraries (`.so`, `.dylib`, DLLs and
their import libraries), and the installed package is shared: `core::net` is the library, and a
consumer's DLL and its executable that both link it share one copy of core-cpp's process and thread
state. Each library's headers include a generated `<Name>Export.hpp` (`core/BaseExport.hpp`,
`core/log/LogExport.hpp`, ...) that says whether the symbols it marks are exported or imported, so a
consumer defines nothing. A static build installs static libraries, and its headers mark nothing.
`core::testing` and `core::testing_main` are static in either.

On Windows the DLLs are installed to `${CMAKE_INSTALL_BINDIR}`, which the consumer's executable must
find at run time: next to it, or on `PATH`.

## What the package re-finds

`core-cppConfig.cmake` calls `find_dependency()` for each row of
[`cmake/CoreCppDependencies.cmake`](https://github.com/contour-terminal/core-cpp/blob/master/cmake/CoreCppDependencies.cmake)
whose targets an installed target links, with that row's `find_package()` arguments: Threads
wherever core-cpp links it, OpenSSL for a build with `CORE_CPP_WITH_TLS`, libunicode for an
installed `core::tui`, Catch2 for an installed `core::testing_main`.

## What the package says about its build

`find_package(core-cpp)` also sets two variables:

| Variable | Value |
|---|---|
| `core-cpp_MANIFEST` | The path of the installed `MANIFEST`, beside `core-cppConfig.cmake` wherever the prefix is |
| `core-cpp_POSITION_INDEPENDENT_CODE` | `TRUE` if every installed library was compiled with CMake's `POSITION_INDEPENDENT_CODE`, `FALSE` otherwise |

**`MANIFEST`** lists the SHA-256 of every source file core-cpp was built from, as `<sha256>  <path>`
lines sorted by path. A consumer that caches something derived from core-cpp's code hashes this file
into the cache's key, and with it the installed `core/Config.hpp`, which has the options.

- It covers the file set of a [vendored copy](../vendoring.md#what-is-copied), in the format of a copy's
  `MANIFEST`. A build of an unmodified release therefore has the same digest lines as the release
  archive's `MANIFEST`; only the `#` header lines differ. So does a checkout's build of that tag.
- The build writes it, not the configure: a file edited, added or removed since the configure is in it
  as the last build saw it. An edit made after the last build is in neither the libraries nor the
  `MANIFEST`.
- It names no commit, path, time, compiler or flag, so equal source trees have equal manifests. It
  does not cover core-cpp's own dependencies, such as libunicode.
- A tree that came with a `MANIFEST`, as the release archive does, gets a new one from its files, so a
  packager's patch shows.

**`core-cpp_POSITION_INDEPENDENT_CODE`** says whether an ELF shared library can link core-cpp's static
libraries. It is read from the targets, so it holds whether the variable
`CMAKE_POSITION_INDEPENDENT_CODE` or a parent project's `set_target_properties()` decided it. `FALSE`
means "not known to be": `-fPIC` in `CMAKE_CXX_FLAGS` alone does not make it `TRUE`, nor does a compiler
that generates such code by default, as on macOS. Every library counts, `core::testing` included, which
is static in a [shared build](#shared-libraries) too. A package meant for such a consumer is configured
with `-DCMAKE_POSITION_INDEPENDENT_CODE=ON`.

## Versions

The version file is `SameMinorVersion` while core-cpp is 0.x, because a minor release may break
the API: `find_package(core-cpp 0.11)` accepts 0.11.z and refuses 0.12.0.

## As a subproject: CORE_CPP_INSTALL

`CORE_CPP_INSTALL` defaults to on when core-cpp is the top-level project and off otherwise, so a
consumer that vendors core-cpp or adds it through CPM installs nothing of core-cpp's.

A parent that installs an export of its own whose targets link core-cpp's turns it on. CMake
refuses such an export otherwise:

```text
install(EXPORT "morphTargets" ...) includes target "morph" which requires target "core-cpp-base"
that is not in any export set.
```

```cmake
CPMAddPackage(NAME core-cpp GITHUB_REPOSITORY contour-terminal/core-cpp GIT_TAG v0.27.0
              OPTIONS "CORE_CPP_INSTALL ON")
```

With it on, core-cpp's targets are in the export set `core-cppTargets`, the parent's export
refers to them as `core::<name>`, and the parent's package config calls
`find_dependency(core-cpp)`.

`core-cpp.install` (`tests/cmake/check-install.cmake`) holds all of this: it installs the build
under test into an empty prefix, moves the prefix, builds and runs `tests/consumer-install` against it, and
configures `tests/consumer-install-nested` with `CORE_CPP_INSTALL` on, which must generate, and
off, which must fail as above. `core-cpp.package` (`tests/cmake/check-package.cmake`) holds what
the package says about its build.

## Installing with vcpkg (overlay port)

The repository carries a [vcpkg](https://vcpkg.io) port as an overlay, in
[`packaging/vcpkg/ports`](https://github.com/contour-terminal/core-cpp/tree/master/packaging/vcpkg/ports):
`core-cpp`, and beside it `libunicode`, which the vcpkg registry does not have yet. Both are in the
one directory an overlay names:

```sh
vcpkg install core-cpp --overlay-ports=<core-cpp checkout>/packaging/vcpkg/ports
```

In manifest mode the directory goes into `vcpkg-configuration.json` (`"overlay-ports"`), and the
consumer depends on `core-cpp`. Either way the package is the one this page describes:
`find_package(core-cpp CONFIG REQUIRED)` through vcpkg's toolchain file.

| Feature | Option | Adds | From vcpkg |
|---|---|---|---|
| `tui-core` | `CORE_CPP_WITH_TUI_CORE` | `core::tui_core` | libunicode (the overlay) |
| `tui` (default) | `CORE_CPP_WITH_TUI` | `core::tui`; implies `tui-core` | |
| `images` (default) | `CORE_CPP_WITH_IMAGES` | image decoding in `core::tui`; implies `tui` | stb |
| `tls` | `CORE_CPP_WITH_TLS` | `core::net_tls` | openssl |
| `tracy` | `CORE_CPP_WITH_TRACY` | Tracy instrumentation of `core::base` | tracy |
| `testing` | `CORE_CPP_CATCH2_MAIN` | `core::testing_main` | catch2 |

Every other module -- base, log, cli, codec, platform, async, net, fs, http, `core::tui_output` and
`core::testing` -- needs no dependency and is always built. The default features are core-cpp's
own option defaults, so `vcpkg install core-cpp` gives the targets a default source build gives;
`core-cpp[core]` leaves the TUI and its dependencies out, and `core-cpp[core,tls]` adds TLS alone.

- **Nothing is fetched.** The port configures with `CORE_CPP_FETCH_DEPS=OFF` and
  `CORE_CPP_TESTING=OFF`, so every dependency is vcpkg's, and a missing one is a configure error.
  libunicode's port downloads the Unicode Character Database itself (checked by hash), so
  libunicode's own configure downloads nothing either.
- **A dynamic triplet builds core-cpp shared** (`CORE_CPP_BUILD_SHARED`, [above](#shared-libraries)),
  `x64-windows` among them; a static one builds it static. libunicode is static on every triplet:
  it marks no symbol for export, so a DLL of it would export nothing.
- **`CORE_CPP_WITH_SYSTEMD` is off.** core-cpp links libsystemd by the path pkg-config reports,
  which an installed package cannot relocate.
- **The source is the release tag** that equals the port's `"version"`. To build an unreleased
  tree instead, set `CORE_CPP_VCPKG_SOURCE_DIR` to it and install with `--editable`: vcpkg hashes
  the port, not the tree, so a binary cache would otherwise answer with a build of an earlier
  commit. On Windows also set `VCPKG_KEEP_ENV_VARS=CORE_CPP_VCPKG_SOURCE_DIR`, or vcpkg drops the
  variable from the port's build. The portfile refuses a tree whose `project()` version is not the
  port's. CI's `vcpkg-port` job builds the checkout this way on `x64-windows` and runs
  `tests/consumer-install` against the result.

The tag v0.25.1 predates the port: its stb row cannot find an installed stb, so from that tag
every feature builds but `images`, a default one. The next release is the first whose tag builds
`vcpkg install core-cpp` as it stands.

Submitting the ports to [microsoft/vcpkg](https://github.com/microsoft/vcpkg) is a maintainer's
step, from such a release: libunicode's first, since core-cpp's depends on it, then core-cpp's,
each with its entry in the registry's version database (`vcpkg x-add-version`). Until then the
overlay is the port.
