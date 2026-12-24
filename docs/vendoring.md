# Vendoring

A project that must build without fetching anything, as a distribution packager requires, can
carry a verbatim copy of core-cpp in its own tree. contour consumes core-cpp this way, so that
packaging contour adds no new dependency. This page is the contract between core-cpp and such a
consumer; it is the design spec's
[Part I §5](https://github.com/contour-terminal/core-cpp/blob/master/docs/superpowers/specs/2026-09-18-core-cpp-design.md).

The tool is [`cmake/CoreCppVendor.cmake`](https://github.com/contour-terminal/core-cpp/blob/master/cmake/CoreCppVendor.cmake),
a CMake script run with `cmake -P`. It needs nothing but CMake and, for `sync`, git.

## The copy is verbatim

- **Byte-identical to a tag, or to a full commit SHA.** Nothing else is a valid source: a branch
  changes under your CI without a commit in your repository.
- **No local changes, ever.** A fix goes to core-cpp, is released as a patch version, and the
  consumer re-vendors that tag. The check below refuses a copy that differs from its manifest,
  so a local edit fails the consumer's own test suite.

## The commands

```sh
# Copy a ref's files into <dir> and write <dir>/MANIFEST. The script is a core-cpp checkout's:
# sync reads a git repository, and REPO defaults to the one the script itself is in.
cmake -DMODE=sync -DREF=<tag or full SHA> -DDEST=<dir> \
      -P <core-cpp checkout>/cmake/CoreCppVendor.cmake

# The same, choosing the modules and the repository explicitly. MODULES is a CMake list, so the
# shell must not see its semicolons: quote the whole -D argument.
cmake -DMODE=sync -DREF=<tag or full SHA> -DDEST=<dir> -DREPO=<url or path> \
      "-DMODULES=base;log;cli;codec;platform;async;net;fs;http;testing" \
      -P <core-cpp checkout>/cmake/CoreCppVendor.cmake

# Verify <dir> against its MANIFEST. Needs no git, and this one IS the copy's own script.
cmake -DMODE=check -DDEST=<dir> -P <dir>/cmake/CoreCppVendor.cmake

# Write the digests of a tree on disk, a checkout or a copy, to <file>. Needs no git either.
cmake -DMODE=manifest -DSOURCE=<core-cpp tree> -DOUTPUT=<file> \
      -P <core-cpp tree>/cmake/CoreCppVendor.cmake
```

- **`REPO`** is a local checkout, a bare repository, or a URL, which is cloned once, bare, into
  the directory `sync` assembles the new copy in — `<dir>.core-cpp-vendor-new`, beside `<dir>` —
  and removed again before that copy is put in place. It defaults to the repository the script
  itself is part of, which is why `sync` is run with a *checkout's* script and never with the
  copy's: from inside a
  copy that default is the repository the copy lives in — yours. `sync` refuses a `REPO` that is
  not the root of its own repository, and a ref whose tree is not core-cpp's, so that
  mis-invocation stops with a message instead of replacing the copy with your own files.
- **`MODULES`** selects which module directories are copied; it defaults to every module the ref
  has. A module that no option can switch off must be in the list, and `sync` reads the ref's own
  `cmake/CoreCppModules.cmake` to refuse a list that leaves one out; `CORE_CPP_WITH_TUI=OFF` is
  what lets contour leave `tui` out, `CORE_CPP_WITH_FS=OFF` leaves `fs` out and
  `CORE_CPP_WITH_HTTP=OFF` leaves `http` out. `text` needs no option to be left out of a copy that
  another project configures, since `CORE_CPP_WITH_TEXT` is off there unless that project turns it on;
  a copy configured as the top-level project sets `CORE_CPP_WITH_TEXT=OFF` when it has no `text`. A copy without the directory of a module whose
  option is still on stops the configure with a message naming that option.
- **`REF`** is a tag or a full 40-character commit SHA, and `sync` refuses anything else. A branch,
  `HEAD` or a short SHA names a different tree from one day to the next, and the manifest would
  then record a ref that cannot restore the copy it describes.
- **`sync` reads git blobs** with `git -c core.autocrlf=false -c core.eol=lf cat-file blob`, so no
  working tree's line-ending settings reach the copy, and it refuses a file containing a CR byte,
  a symbolic link and a submodule.
- **A refusal leaves the previous copy exactly as it was.** `sync` assembles the whole new copy in
  `<dir>.core-cpp-vendor-new` — a *sibling* of `<dir>`, not something inside it — and touches
  `<dir>` itself only once that copy is complete and legal. Every refusal deletes the sibling on
  its way out, so a `DEST` that a refused `sync` found still passes its own `check` afterwards, with
  nothing new beside it.
- **`<dir>` is the old copy or the new one, never half of each, and never an unfinished one.** The
  `MANIFEST` is written into `<dir>.core-cpp-vendor-new` *before* the swap, so that tree is already
  a copy you could verify. Putting it in place is then two directory renames — `<dir>` to
  `<dir>.core-cpp-vendor-old`, then `<dir>.core-cpp-vendor-new` to `<dir>` — and the old copy is
  deleted only after both have succeeded. Whichever of the two directories exists when a `sync`
  stops, for any reason including being killed, is a complete copy that passes `check`.
  If the second rename fails, and on Windows a rename can fail on an open handle, a lock or a
  scanner, the previous copy is put back and `sync` refuses. If that restore fails too, `sync`
  refuses and names both directories, deleting neither, so you can adopt either one by renaming it
  to `<dir>`. A `<dir>.core-cpp-vendor-old` you find on disk is a previous run that got that far:
  it holds the only copy of what was there, so `sync` refuses to run again — before it reads
  anything — until you have moved it back or deleted it.
- **`sync` replaces the copy it finds, whole.** `<dir>` is swapped for the new tree rather than
  edited in place, so a file the new ref no longer has is gone rather than left behind. What it
  refuses to replace: a `<dir>` holding files and no manifest, because that is not a copy of ours;
  a `<dir>` that is a regular file rather than a directory, because that is someone's file; and a
  `<dir>` that is a symbolic link, because the swap would replace the link rather than write
  through it -- point `DEST` at the directory the link names instead. All three are refused before
  anything is read or written.
- **`MANIFEST`** starts with header lines naming the repository, the ref, the commit, the modules
  and the file count (`# repository ...`, `# ref ...`, `# commit ...`, `# modules ...`,
  `# files ...`), followed by one `<sha256>  <path>` line per file, sorted by path. It is written
  with LF endings whatever the host ran `sync`, because you commit this file: two correct syncs of
  the same tag from a Windows and a Linux machine must not differ in every line. The copied files
  themselves are the commit's bytes whatever the host.
- **`check` refuses** a hash mismatch, a file the manifest lists that is missing, and a file the
  manifest does not list. It also refuses a manifest that is not one, because an emptied copy
  beside an emptied manifest would otherwise have nothing left to disagree about and would pass:
  a line that is neither a `#` header nor `<sha256>  <path>`; a missing `# repository` or `# ref`
  line; a `# commit` that is not 40 lowercase hex digits; and a `# files` count that is absent, is
  not a number, is zero, or disagrees with the lines below it. It reports every refusal that
  applies, not only the first.
- **`manifest` lists the same file set in the same format**, so the digest lines of an unmodified tree
  are those of its copy's `MANIFEST`. It describes the files as they lie on disk, edited or not, so its
  header names no repository, ref or commit, and `check` refuses such a file in a copy's place. The
  build runs it for the `MANIFEST` of an
  [installed package](getting-started/install.md#what-the-package-says-about-its-build).
- **File modes are outside the contract.** The copy is bytes and paths; `sync` writes every blob as
  an ordinary file and `check` compares no mode, so a `100755` blob arrives without its execute
  bit and a `chmod` inside a copy is invisible. Nothing in the file set is executable today, and
  nothing in it may become executable without this line changing first.

## What is copied

- `CMakeLists.txt` and `cmake/**`;
- everything directly in `src/core/` (the `base` module: its headers, its sources, its own
  `CMakeLists.txt` and `Config.hpp.in`, without which the copy does not configure);
- `src/core/<module>/**` for each module in `MODULES`, the modules' own `*_test.cpp` files
  included;
- `LICENSE`, `NOTICE`, `README.md`, `CHANGELOG.md`, `.clang-format` and `.clang-tidy`.

The top-level `tests/` directory is not part of the set. It holds the checks over core-cpp's own
tree and build contract (hygiene, exit codes, canaries), not the module suites, which are the
`*_test.cpp` files beside each module's sources and so ARE in the copy. `CORE_CPP_TESTING` is off
by default for a subproject; turned on in a vendored copy (0.2.1 and later), it registers and builds
the module suites of the modules copied, fetches or finds Catch2 3.8 like any other configure, and
says in one status line that it left `tests/` out. Before 0.2.1 it stopped the configure instead.
CI's `consumer-smoke (vendored)` leg runs those suites from the exported copy.

## What the consumer does

1. **Mark the copy as binary for git and skip it in formatting:** `.gitattributes` gets
   `vendor/core-cpp/** -text`, and `.clang-format-ignore` gets `vendor/**`. Otherwise a
   checkout's line-ending conversion or a formatting run changes the bytes the manifest pins.
2. **Add it without fetching and without building what you do not link:**

   ```cmake
   set(CORE_CPP_FETCH_DEPS OFF)
   add_subdirectory(vendor/core-cpp SYSTEM EXCLUDE_FROM_ALL)
   ```

   With `CORE_CPP_FETCH_DEPS OFF`, a dependency that neither your project nor `find_package`
   provides stops the configure with the option that needed it, instead of reaching the network.
3. **Register the verbatim check as a test**, so a local edit fails your own suite:

   ```cmake
   add_test(NAME core-cpp-vendored-copy
            COMMAND ${CMAKE_COMMAND} -DMODE=check
                    -DDEST=${CMAKE_CURRENT_SOURCE_DIR}/vendor/core-cpp
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/vendor/core-cpp/cmake/CoreCppVendor.cmake)
   ```

To move to a new release, run `sync` with the new tag and commit the result as one change.

`tests/consumer-vendored/` in core-cpp is exactly this, as a project of its own: core-cpp's own CI
exports a copy of each commit, then configures, builds and verifies it inside a container with no
network and no git, which is what a packager's build has.

## Release archives

Each release also carries `core-cpp-vX.Y.Z-vendor.tar.gz`, the exported file set of that tag,
and a `SHA256SUMS` file, for a packager who vendors without git.
