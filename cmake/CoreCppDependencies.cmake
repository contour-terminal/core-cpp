# SPDX-License-Identifier: Apache-2.0
#
# The dependency table of Part I §3, and how each row is resolved.
#
#   core_cpp_dependency(<name> WHEN <condition>... TARGETS <target>...
#                       [FIND_PACKAGE <find_package() arguments>...]
#                       [CPM <CPMAddPackage() arguments>... | NO_FETCH]
#                       [WRAP <function>])
#
# WHEN is an if() condition over options, e.g. `CORE_CPP_TESTING OR CORE_CPP_CATCH2_MAIN`.
# core_cpp_resolve_dependencies() resolves every row whose condition holds, stopping at
# the first step that provides all of TARGETS:
#
#   1. the parent project already defines them;
#   2. find_package(<FIND_PACKAGE arguments> QUIET);
#   3. CPMAddPackage(<CPM arguments>), only with CORE_CPP_FETCH_DEPS=ON and never for
#      a NO_FETCH row;
#   4. otherwise a FATAL_ERROR that names the condition that needed the dependency.
#
# WRAP names a function that runs after find_package() or CPM has provided the
# dependency and turns what it provides into TARGETS, for example an INTERFACE
# target over a DOWNLOAD_ONLY source tree. It is called with the dependency's name
# and sees <name>_SOURCE_DIR.
#
# libsystemd (CORE_CPP_WITH_SYSTEMD) takes no row: it is found with pkg-config in
# src/core/platform/CMakeLists.txt and linked by value, because a PkgConfig::libsystemd imported
# target would be classified by CoreCppInstall.cmake but never re-created by the installed package
# config, which would break a consumer's link.
#
# The table is the whole list: adding a dependency takes an option, a row here and a
# CHANGELOG entry. Rows are added by the task that first needs them, so a configure
# never fetches what nothing links.

include_guard(GLOBAL)

function(core_cpp_dependency name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "NO_FETCH" "WRAP" "WHEN;TARGETS;FIND_PACKAGE;CPM")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "core_cpp_dependency(${name}): unexpected arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT arg_WHEN OR NOT arg_TARGETS)
        message(FATAL_ERROR "core_cpp_dependency(${name}): WHEN and TARGETS are required.")
    endif()
    if(arg_NO_FETCH AND arg_CPM)
        message(FATAL_ERROR "core_cpp_dependency(${name}): NO_FETCH and CPM contradict each other.")
    endif()
    if(NOT arg_NO_FETCH AND NOT arg_CPM)
        message(FATAL_ERROR "core_cpp_dependency(${name}): say how to fetch it (CPM ...) or that it never is (NO_FETCH).")
    endif()
    if(name IN_LIST CORE_CPP_DEPENDENCIES)
        message(FATAL_ERROR "core_cpp_dependency(${name}): declared twice.")
    endif()
    set(CORE_CPP_DEPENDENCIES ${CORE_CPP_DEPENDENCIES} ${name} PARENT_SCOPE)
    foreach(field IN ITEMS WHEN WRAP TARGETS FIND_PACKAGE CPM NO_FETCH)
        set(CORE_CPP_DEPENDENCY_${name}_${field} "${arg_${field}}" PARENT_SCOPE)
    endforeach()
endfunction()

## @brief TRUE in @p outVar when every target of dependency @p name exists.
function(core_cpp_dependency_present name outVar)
    set(present TRUE)
    foreach(target IN LISTS CORE_CPP_DEPENDENCY_${name}_TARGETS)
        if(NOT TARGET ${target})
            set(present FALSE)
        endif()
    endforeach()
    set(${outVar} ${present} PARENT_SCOPE)
endfunction()

## @brief Compiles every library a fetched dependency defined in @p directory, and in the directories
## below it, with core-cpp's sanitizer flags (CORE_CPP_SANITIZERS).
##
## A sanitized build instruments everything it links, not only core-cpp's own code: MSVC refuses to
## link objects whose container annotations differ (LNK2038 `annotate_string`, `annotate_vector`,
## between an /fsanitize=address test and a Catch2 or libunicode built without it, core-cpp#38), and
## elsewhere an uninstrumented library is a blind spot in what the sanitizer checks. Only what core-cpp
## fetched is touched: what the parent provides or find_package() finds was built by someone else.
## CORE_CPP_SANITIZERS is refused outside a top-level build, so a parent's targets never get here.
function(core_cpp_instrument_fetched directory)
    if(NOT CORE_CPP_SANITIZER_FLAGS)
        return()
    endif()
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
        get_target_property(type ${target} TYPE)
        if(NOT type MATCHES "^(STATIC|SHARED|MODULE|OBJECT)_LIBRARY$")
            continue()
        endif()
        # As core_cpp_apply_toolchain() instruments core-cpp's own targets.
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${CORE_CPP_SANITIZER_FLAGS}>)
        if(NOT CORE_CPP_MSVC_DRIVER AND type MATCHES "^(SHARED|MODULE)_LIBRARY$")
            target_link_options(${target} PRIVATE ${CORE_CPP_SANITIZER_FLAGS})
        endif()
    endforeach()
    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
        core_cpp_instrument_fetched("${subdirectory}")
    endforeach()
endfunction()

## @brief Resolves dependency @p name, or stops the configure saying why it cannot.
##
## A function rather than inline code, so that what find_package() and CPM leave
## behind stays local to it. Imported targets are directory-scoped, and fetched
## ones are global, so both outlive the call.
function(core_cpp_resolve_dependency name)
    list(JOIN CORE_CPP_DEPENDENCY_${name}_WHEN " " when)
    set(wrap "${CORE_CPP_DEPENDENCY_${name}_WRAP}")
    set(targets "${CORE_CPP_DEPENDENCY_${name}_TARGETS}")

    core_cpp_dependency_present(${name} present)
    if(present)
        message(STATUS "[core-cpp] ${name}: from the parent project (${targets})")
        return()
    endif()

    set(findArgs ${CORE_CPP_DEPENDENCY_${name}_FIND_PACKAGE})
    list(JOIN findArgs " " findCall)
    set(findCall "find_package(${findCall})")
    if(findArgs)
        list(GET findArgs 0 package)
        find_package(${findArgs} QUIET)
        if(${package}_FOUND)
            if(wrap)
                cmake_language(CALL ${wrap} ${name})
            endif()
            core_cpp_dependency_present(${name} present)
            if(present)
                set(version "")
                if(${package}_VERSION)
                    set(version ", version ${${package}_VERSION}")
                endif()
                message(STATUS "[core-cpp] ${name}: found by ${findCall}${version}")
                return()
            endif()
        endif()
    endif()

    set(needs "${name} is needed because `${when}` holds")
    if(CORE_CPP_DEPENDENCY_${name}_NO_FETCH)
        message(FATAL_ERROR
            "${needs}, but ${findCall} did not provide ${targets}, and it is never fetched. "
            "Install it, or make `${when}` false.")
    endif()
    if(NOT CORE_CPP_FETCH_DEPS)
        message(FATAL_ERROR
            "${needs}, but neither the parent project nor ${findCall} provides ${targets}, and "
            "CORE_CPP_FETCH_DEPS is OFF. Provide it, set CORE_CPP_FETCH_DEPS=ON, or make `${when}` false.")
    endif()

    if(NOT COMMAND CPMAddPackage)
        include("${CORE_CPP_SOURCE_DIR}/cmake/CPM.cmake")
    endif()
    CPMAddPackage(${CORE_CPP_DEPENDENCY_${name}_CPM})
    # A DOWNLOAD_ONLY package (stb) adds no directory, and so builds nothing to instrument.
    if(NOT "DOWNLOAD_ONLY" IN_LIST CORE_CPP_DEPENDENCY_${name}_CPM)
        core_cpp_instrument_fetched("${${CPM_LAST_PACKAGE_NAME}_SOURCE_DIR}")
    endif()
    if(wrap)
        cmake_language(CALL ${wrap} ${name})
    endif()
    core_cpp_dependency_present(${name} present)
    if(NOT present)
        message(FATAL_ERROR "[core-cpp] ${name}: CPM fetched it, but it did not provide ${targets}.")
    endif()
    list(JOIN CORE_CPP_DEPENDENCY_${name}_CPM " " printable)
    message(STATUS "[core-cpp] ${name}: fetched by CPMAddPackage(${printable})")
endfunction()

## @brief Resolves every row of the table whose WHEN condition holds, in table order.
function(core_cpp_resolve_dependencies)
    foreach(name IN LISTS CORE_CPP_DEPENDENCIES)
        if(${CORE_CPP_DEPENDENCY_${name}_WHEN})
            core_cpp_resolve_dependency(${name})
        endif()
    endforeach()
endfunction()

# --- the table ---------------------------------------------------------------

# Threads, except under single-threaded Emscripten: linking it there would force
# -pthread, and with it SharedArrayBuffer, onto every consumer.
set(CORE_CPP_USE_THREADS ON)
if(CORE_CPP_SINGLE_THREADED_WASM)
    set(CORE_CPP_USE_THREADS OFF)
endif()
set(THREADS_PREFER_PTHREAD_FLAG ON)
core_cpp_dependency(Threads
    WHEN CORE_CPP_USE_THREADS
    TARGETS Threads::Threads
    FIND_PACKAGE Threads
    NO_FETCH)

## @brief WRAP of the Catch2 row: a Catch2 that core-cpp built from source is compiled as C++23.
##
## Catch2 compiles parts of itself only when the standard has them: the
## StringMaker<std::string_view> specialization needs C++17. Built at the compiler's default,
## which is C++14 on MSVC, it lacks them, and a C++23 test that CHECKs a string_view fails to
## link (LNK2019). A top-level build sets CMAKE_CXX_STANDARD, but core-cpp may not set that for a
## parent, so the standard goes on the targets core-cpp created. It sets properties, not CPM
## OPTIONS, which would write a cache entry into the parent's cache. An IMPORTED Catch2 (from
## find_package) was built by someone else and is left alone; one the parent provided never
## reaches a WRAP.
function(core_cpp_catch2_standard name)
    foreach(alias IN ITEMS Catch2::Catch2 Catch2::Catch2WithMain)
        if(NOT TARGET ${alias})
            continue()
        endif()
        get_target_property(imported ${alias} IMPORTED)
        if(imported)
            continue()
        endif()
        get_target_property(real ${alias} ALIASED_TARGET)
        if(NOT real)
            set(real ${alias})
        endif()
        set_target_properties(${real} PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    endforeach()
endfunction()

# Catch2 for core-cpp's own tests and for core::testing_main, which consumers link to their tests.
core_cpp_dependency(Catch2
    WHEN CORE_CPP_TESTING OR CORE_CPP_CATCH2_MAIN
    TARGETS Catch2::Catch2
    FIND_PACKAGE Catch2 3.8
    CPM NAME Catch2 VERSION 3.8.0 GITHUB_REPOSITORY catchorg/Catch2 EXCLUDE_FROM_ALL YES SYSTEM YES
    WRAP core_cpp_catch2_standard)

# OpenSSL, for core::net_tls: taken from the system, never fetched (Part I §3). It is linked PRIVATE
# and no OpenSSL type appears in a core-cpp header, so what a consumer's own code sees of OpenSSL is
# whatever that consumer includes itself.
core_cpp_dependency(OpenSSL
    WHEN CORE_CPP_WITH_TLS
    TARGETS OpenSSL::SSL OpenSSL::Crypto
    FIND_PACKAGE OpenSSL
    NO_FETCH)

# libunicode, for core::tui_core (and so core::tui): grapheme segmentation, east-asian width and the
# codepoint property tables. For the TUI alone: core::tui_output includes none of it, and CORE_CPP_WITH_TUI_OUTPUT
# builds that leaf with this row off (tests/consumer-tui-output asserts nothing here is fetched). 0.9.3 is what endo pins (f774a210), and its scan_text() fix (a zero-width codepoint after
# an ASCII base) is what core::tui's grapheme handling is written against; it is also at or above
# contour's LIBUNICODE_MINIMAL_VERSION, so a consumer that has both gets one library.
#
# PEDANTIC_COMPILER OFF because libunicode's own warning set is not core-cpp's to satisfy: a fetched
# copy is built here, and a warning of a compiler libunicode 0.9.3 predates would land in this
# build. PEDANTIC_COMPILER_WERROR is already OFF upstream and is pinned so a default change cannot
# make someone else's warning fatal here. The four LIBUNICODE_* options drop the parts of it nothing
# links: its tests, benchmarks, CLI tools and examples. BUILD_SHARED_LIBS OFF is endo's pin and is
# kept: libunicode's target is linked PUBLIC from `core::tui_core`, so in a consumer configured with
# BUILD_SHARED_LIBS=ON a fetched libunicode would come out shared behind a static core-cpp, and
# every consumer of `core::tui_core` would need that shared object at run time to use a library it never
# asked to be shared. A libunicode found rather than fetched is whatever that installation is.
#
# A first configure with CORE_CPP_WITH_TUI_CORE on and no installed libunicode fetches it from GitHub,
# and libunicode's own configure then downloads UCD.zip and idna/IdnaMappingTable.txt from
# www.unicode.org -- the only host this build fetches from outside GitHub
# (docs/getting-started/building.md).
#
# Under WASI, LIBUNICODE_SIMD_IMPLEMENTATION none: libunicode's default for a processor it does not know is
# std::experimental::simd, which wasi-sdk's libc++ does not have. A WASI build takes the tables a native
# configure generated (CPM_libunicode_SOURCE, or an installed libunicode), never the generator or UCD.zip
# (docs/design/tui-headless.md, "Where the tables come from").
set(_coreCppLibunicodePlatformOptions "")
if(CORE_CPP_PLATFORM_WASI)
    list(APPEND _coreCppLibunicodePlatformOptions "LIBUNICODE_SIMD_IMPLEMENTATION none")
endif()

## @brief WRAP of the libunicode row: position-independent code in a shared build, and under WASI,
## where the row turns libunicode's SIMD off, a libunicode core-cpp built from source compiles without
## -Wunused-template.
##
## A shared `core::tui_core` links libunicode's static archives into itself, and a shared object
## cannot take code that is not position-independent. The property is set on the two targets of a
## libunicode core-cpp built from source (a find_package()d one is whatever its installation is).
##
## With no SIMD, libunicode 0.9.3's `scan.cpp` leaves its `ascending()` template unused, so a consumer
## that compiles everything beneath it with -Werror -- tests/consumer-tui-core does -- fails on a choice
## core-cpp made. The warning is turned off on that target alone, PRIVATE, and only in the configuration
## that causes it; the source fix (`ascending()` under the SIMD branch) belongs in libunicode. An
## IMPORTED libunicode was built by someone else and is left alone.
function(core_cpp_libunicode_without_simd name)
    if(NOT TARGET unicode::unicode)
        return()
    endif()
    get_target_property(real unicode::unicode ALIASED_TARGET)
    if(NOT real)
        set(real unicode::unicode)
    endif()
    get_target_property(imported ${real} IMPORTED)
    if(imported)
        return()
    endif()
    if(CORE_CPP_BUILD_SHARED)
        foreach(target IN ITEMS ${real} unicode_ucd)
            if(TARGET ${target})
                set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
            endif()
        endforeach()
    endif()
    if(CORE_CPP_PLATFORM_WASI)
        target_compile_options(${real} PRIVATE -Wno-unused-template)
    endif()
endfunction()
# core::text needs libunicode's UTS #46 (libunicode/idna.h), which no release has yet: the row pins the
# commit of libunicode's feat/uts46-idna branch that adds it, which is to be released as 0.10.0 (an ABI
# break: codepoint_properties grew). Before core-cpp merges this, 0.10.0 must be released, and the row's
# GIT_TAG must name its tag.
#
# The version find_package() asks for is what the modules being built need: 0.10.0 for core::text,
# 0.9.3 for the headless TUI alone, so a TUI-only consumer keeps the libunicode it has (the vcpkg
# overlay port's, say) and a core-cpp package installed without core::text re-finds no newer one.
set(_coreCppLibunicodeMinimum 0.9.3)
if(CORE_CPP_WITH_TEXT)
    set(_coreCppLibunicodeMinimum 0.10.0)
endif()
core_cpp_dependency(libunicode
    WHEN CORE_CPP_NEEDS_LIBUNICODE
    TARGETS unicode::unicode
    FIND_PACKAGE libunicode ${_coreCppLibunicodeMinimum}
    CPM NAME libunicode VERSION 0.10.0 GITHUB_REPOSITORY contour-terminal/libunicode
        GIT_TAG 21dace7636097dd04c86b3155f10d30f1b2c69e3
        EXCLUDE_FROM_ALL YES SYSTEM YES
        OPTIONS "LIBUNICODE_TESTING OFF" "LIBUNICODE_BENCHMARK OFF" "LIBUNICODE_TOOLS OFF"
                "LIBUNICODE_EXAMPLES OFF" "PEDANTIC_COMPILER OFF" "PEDANTIC_COMPILER_WERROR OFF"
                "BUILD_SHARED_LIBS OFF" ${_coreCppLibunicodePlatformOptions}
    WRAP core_cpp_libunicode_without_simd)

## @brief WRAP of the stb row: the INTERFACE target over the headers find_package() or CPM provided.
##
## stb is a set of single-header libraries with no build system, so there is nothing to add as a
## subdirectory: an installed stb is a directory of headers a find module names in Stb_INCLUDE_DIR,
## and a fetched one is the DOWNLOAD_ONLY source tree. This turns either into a target. SYSTEM,
## because stb_image.h and stb_image_resize2.h do not compile clean under core-cpp's pedantic set and
## are not core-cpp's to fix.
function(core_cpp_stb_target name)
    if(TARGET stb_image)
        return()
    endif()
    if(${name}_SOURCE_DIR)
        set(includeDir "${${name}_SOURCE_DIR}")
    elseif(Stb_INCLUDE_DIR)
        set(includeDir "${Stb_INCLUDE_DIR}")
    else()
        return()
    endif()
    add_library(stb_image INTERFACE)
    target_include_directories(stb_image SYSTEM INTERFACE "${includeDir}")
endfunction()

# stb, for core::tui's image loading and scaling (stb_image.h, stb_image_resize2.h). Pinned to a
# commit: stb publishes no releases, and endo's `GIT_TAG master` (f774a210) is not a build anyone
# can reproduce. The pin is the commit endo's own CPM cache holds, so this is the code endo's tui
# was written against. Never fetched under Emscripten, where CORE_CPP_WITH_IMAGES is off.
#
# stb ships no build system, no config package and no version, so there is nothing a system copy
# could be checked against. What an installation has is headers, and `find_package(Stb)` finds them
# through a find module named Stb -- vcpkg's stb port ships it (Stb_FOUND, Stb_INCLUDE_DIR), and a
# packager without one puts their own on CMAKE_MODULE_PATH. Without that row a build with
# CORE_CPP_FETCH_DEPS=OFF could not have CORE_CPP_WITH_IMAGES at all, which is how vcpkg and a
# distribution build (core-cpp#55; tests/cmake/check-system-stb.cmake). With no Stb module the
# lookup finds nothing, quietly, and the row is fetched as before. A parent project that already has
# stb defines the `stb_image` target before core-cpp is added, which resolution step 1 finds.
# NO_FETCH is not set -- without a fetch, an installation or a parent's target there is no stb at
# all, and CORE_CPP_WITH_IMAGES is the switch that says whether it is needed. stb_image is linked
# $<BUILD_INTERFACE:...> (src/core/tui/CMakeLists.txt), so an installed package re-finds no stb.
core_cpp_dependency(stb
    WHEN CORE_CPP_WITH_IMAGES
    TARGETS stb_image
    FIND_PACKAGE Stb
    CPM NAME stb GITHUB_REPOSITORY nothings/stb
        GIT_TAG f1c79c02822848a9bed4315b12c8c8f3761e1296 DOWNLOAD_ONLY YES
    WRAP core_cpp_stb_target)

# Tracy, when core-cpp is instrumented for it: core::base links the client PUBLIC and
# <core/Profiling.hpp> includes its header. The version is the one contour's cmake/Tracy.cmake
# pins (6777ff05), because a client and the profiler that reads its captures must match. A fetched
# client is built as contour builds it: TRACY_ENABLE, which is off upstream and would compile the
# client away to nothing, and TRACY_ONLY_LOCALHOST, which keeps the listening socket and the
# client's announcement on this machine. Those are Tracy's options, set only when core-cpp fetches it.
core_cpp_dependency(Tracy
    WHEN CORE_CPP_WITH_TRACY
    TARGETS Tracy::TracyClient
    FIND_PACKAGE Tracy 0.14.1
    CPM NAME tracy VERSION 0.14.1 GITHUB_REPOSITORY wolfpld/tracy GIT_TAG v0.14.1
        EXCLUDE_FROM_ALL YES SYSTEM YES
        OPTIONS "TRACY_ENABLE ON" "TRACY_STATIC ON" "TRACY_ONLY_LOCALHOST ON")
