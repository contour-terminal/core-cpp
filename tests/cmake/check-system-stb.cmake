# SPDX-License-Identifier: Apache-2.0
#
# Proves that the stb row of cmake/CoreCppDependencies.cmake is satisfied by an INSTALLED stb, so a
# build with CORE_CPP_FETCH_DEPS=OFF -- a vcpkg port, a distribution package (core-cpp#55) -- can have
# CORE_CPP_WITH_IMAGES:
#
#   - an stb that find_package(Stb) finds becomes `stb_image`, over the directory the find module
#     names in Stb_INCLUDE_DIR, and nothing is fetched;
#   - a parent's own `stb_image` target is taken as it is, and the installed one is not consulted;
#   - with neither, the configure is refused naming find_package(Stb) and CORE_CPP_FETCH_DEPS.
#
# The installed stb is a prefix holding one header and a find module shaped like the one vcpkg's stb
# port ships (find_path() of stb_image.h, Stb_FOUND, Stb_INCLUDE_DIR). Each scenario configures a
# project of its own with no language enabled: the real dependency table, with every row but stb's
# switched off, and Threads provided as a parent would provide it, since FindThreads needs a compiler.
#
# Usage: cmake -DROOT=<source root> -DWORK_DIR=<scratch directory>
#              [-DGENERATOR=<generator>] [-DMAKE_PROGRAM=<its build tool>]
#              -P tests/cmake/check-system-stb.cmake

cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED ROOT OR NOT EXISTS "${ROOT}/cmake/CoreCppDependencies.cmake")
    message(FATAL_ERROR "check-system-stb: ROOT ('${ROOT}') does not name core-cpp's source root.")
endif()
if(NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "check-system-stb: WORK_DIR is not set.")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")

# The installation: a header under <prefix>/include, and the find module that finds it.
set(prefix "${WORK_DIR}/prefix")
set(modules "${WORK_DIR}/modules")
file(WRITE "${prefix}/include/stb_image.h" "// stand-in for an installed stb_image.h\n")
file(WRITE "${modules}/FindStb.cmake" [=[
find_path(Stb_INCLUDE_DIR NAMES stb_image.h PATH_SUFFIXES include)
include("${CMAKE_ROOT}/Modules/FindPackageHandleStandardArgs.cmake")
find_package_handle_standard_args(Stb DEFAULT_MSG Stb_INCLUDE_DIR)
mark_as_advanced(Stb_INCLUDE_DIR)
]=])

# Every row's WHEN is set, so only the stb row is resolved; the CPM bootstrap is never reached with
# CORE_CPP_FETCH_DEPS off, which is the point. The project writes what `stb_image` ended up over.
set(preamble [=[
cmake_minimum_required(VERSION 3.25)
project(core-cpp-system-stb-scenario LANGUAGES NONE)
set(CORE_CPP_SOURCE_DIR "${ROOT}")
set(CORE_CPP_FETCH_DEPS OFF)
set(CORE_CPP_TESTING OFF)
set(CORE_CPP_CATCH2_MAIN OFF)
set(CORE_CPP_WITH_TLS OFF)
set(CORE_CPP_WITH_TUI_CORE OFF)
set(CORE_CPP_NEEDS_LIBUNICODE OFF)
set(CORE_CPP_WITH_TRACY OFF)
set(CORE_CPP_WITH_IMAGES ON)
add_library(Threads::Threads INTERFACE IMPORTED)
]=])
set(epilogue [=[
include("${ROOT}/cmake/CoreCppDependencies.cmake")
core_cpp_resolve_dependencies()
if(NOT TARGET stb_image)
    message(FATAL_ERROR "the stb row resolved, and there is no stb_image target")
endif()
get_target_property(includeDirs stb_image INTERFACE_INCLUDE_DIRECTORIES)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/stb-include.txt" "${includeDirs}")
]=])

# "<scenario>|<expected: the include directory stb_image is over, or REFUSED:<regex>>|<CMake>". The
# scenarios that have an installation are configured with it on the module and prefix paths.
set(scenarios
    "installed|${prefix}/include|"
    "parent-target|${WORK_DIR}/parent-stb|add_library(stb_image INTERFACE)\ntarget_include_directories(stb_image INTERFACE \"${WORK_DIR}/parent-stb\")"
    "absent|REFUSED:find_package\\(Stb\\).*CORE_CPP_FETCH_DEPS is OFF|")
set(withInstallation installed parent-target)

set(generatorArguments "")
if(GENERATOR)
    list(APPEND generatorArguments -G "${GENERATOR}")
endif()
if(MAKE_PROGRAM)
    list(APPEND generatorArguments "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()

set(failures "")
foreach(row IN LISTS scenarios)
    string(FIND "${row}" "|" bar)
    string(SUBSTRING "${row}" 0 ${bar} scenario)
    math(EXPR rest "${bar} + 1")
    string(SUBSTRING "${row}" ${rest} -1 row)
    string(FIND "${row}" "|" bar)
    string(SUBSTRING "${row}" 0 ${bar} expected)
    math(EXPR rest "${bar} + 1")
    string(SUBSTRING "${row}" ${rest} -1 body)
    set(arguments "")
    if(scenario IN_LIST withInstallation)
        set(arguments "-DCMAKE_MODULE_PATH=${modules}" "-DCMAKE_PREFIX_PATH=${prefix}")
    endif()

    set(dir "${WORK_DIR}/${scenario}")
    file(WRITE "${dir}/CMakeLists.txt" "${preamble}\n${body}\n${epilogue}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" ${generatorArguments} "-DROOT=${ROOT}" ${arguments} -S "${dir}" -B "${dir}/build"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE output
        ERROR_VARIABLE output)
    string(REGEX REPLACE "[\r\n]+[ \t]*" " " output "${output}")

    if(expected MATCHES "^REFUSED:(.*)$")
        set(pattern "${CMAKE_MATCH_1}")
        if(rc EQUAL 0)
            message(STATUS "FAIL  ${scenario}: was not refused")
            list(APPEND failures ${scenario})
        elseif(NOT output MATCHES "${pattern}")
            message(STATUS "FAIL  ${scenario}: refused, but not by name ('${pattern}'): ${output}")
            list(APPEND failures ${scenario})
        else()
            message(STATUS "ok    ${scenario}: refused, naming '${pattern}'")
        endif()
    elseif(NOT rc EQUAL 0)
        message(STATUS "FAIL  ${scenario}: refused (${rc}): ${output}")
        list(APPEND failures ${scenario})
    else()
        file(READ "${dir}/build/stb-include.txt" includeDirs)
        if(includeDirs STREQUAL expected)
            message(STATUS "ok    ${scenario}: stb_image is over ${includeDirs}")
        else()
            message(STATUS "FAIL  ${scenario}: stb_image is over '${includeDirs}', expected '${expected}'")
            list(APPEND failures ${scenario})
        endif()
    endif()
endforeach()

if(failures)
    message(FATAL_ERROR "check-system-stb: failed: ${failures}")
endif()
message(STATUS "check-system-stb: every scenario held")
