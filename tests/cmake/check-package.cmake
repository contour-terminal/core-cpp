# SPDX-License-Identifier: Apache-2.0
#
# What the installed package says about the build it came from (cmake/CoreCppInstall.cmake):
#
#   - its MANIFEST has the digest of every source file as the build saw it: the same for equal trees,
#     a checkout or an unpacked release archive; different after an edit, a new file or a removed one,
#     without another configure; and never the MANIFEST an archive came with;
#   - core-cpp_POSITION_INDEPENDENT_CODE says how the targets are compiled, whoever decided it.
#
#   cmake -DSOURCE_DIR=<core-cpp> -DWORK_DIR=<dir> [-DGENERATOR=<g>] [-DMAKE_PROGRAM=<p>]
#         [-DCXX_COMPILER=<c>] [-DBUILD_TYPE=<t>] [-DTOOLCHAIN_FILE=<f>] -P tests/cmake/check-package.cmake
#
# It configures, builds the one target that writes the MANIFEST, and compiles no library: the package
# files are complete in the build tree before anything is installed. Installing them, and what a
# consumer finds, is tests/cmake/check-install.cmake's; an archive that MODE=sync wrote, built with
# position-independent code and installed, is CI's consumer-smoke (vendored) leg.

cmake_minimum_required(VERSION 3.25)

foreach(required IN ITEMS SOURCE_DIR WORK_DIR)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "check-package: -D${required}=... is required")
    endif()
endforeach()
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

set(toolchainArgs "")
foreach(row IN ITEMS "MAKE_PROGRAM|CMAKE_MAKE_PROGRAM" "CXX_COMPILER|CMAKE_CXX_COMPILER"
                     "BUILD_TYPE|CMAKE_BUILD_TYPE" "TOOLCHAIN_FILE|CMAKE_TOOLCHAIN_FILE")
    string(REPLACE "|" ";" row "${row}")
    list(GET row 0 argument)
    list(GET row 1 variable)
    if(${argument})
        list(APPEND toolchainArgs "-D${variable}=${${argument}}")
    endif()
endforeach()
if(GENERATOR)
    list(APPEND toolchainArgs -G "${GENERATOR}")
endif()
# Only what is always built, so that no case needs a dependency.
set(minimalOptions "")
foreach(option IN ITEMS WITH_TUI WITH_TUI_CORE WITH_TUI_OUTPUT WITH_IMAGES WITH_FS WITH_HTTP WITH_TEXT WITH_TLS
                        WITH_SYSTEMD CATCH2_MAIN TESTING BUILD_EXAMPLES FETCH_DEPS)
    list(APPEND minimalOptions "-DCORE_CPP_${option}=OFF")
endforeach()

## @brief Runs a command, failing the check with its output unless its exit status is 0.
function(core_cpp_package_run what)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "check-package: ${what} failed (exit ${rc}):\n${out}\n${err}")
    endif()
endfunction()

## @brief Configures @p source into @p build with the arguments that follow.
function(core_cpp_package_configure source build)
    core_cpp_package_run("configuring ${source}"
        "${CMAKE_COMMAND}" -S "${source}" -B "${build}" ${toolchainArgs} ${minimalOptions}
        -DUSE_COMPILER_CACHE=OFF ${ARGN})
endfunction()

## @brief Builds the MANIFEST of the core-cpp build @p build and sets @p outVar to its content.
function(core_cpp_package_manifest build outVar)
    core_cpp_package_run("building the MANIFEST in ${build}"
        "${CMAKE_COMMAND}" --build "${build}" --target core-cpp-manifest)
    file(READ "${build}/core-cpp-package/MANIFEST" content)
    set(${outVar} "${content}" PARENT_SCOPE)
endfunction()

## @brief Requires that the package of the core-cpp build @p build says @p wanted (TRUE or FALSE) of
## its position independence.
function(core_cpp_package_expect_pic what build wanted)
    file(STRINGS "${build}/core-cpp-package/core-cppConfig.cmake" said
         REGEX "^set\\(core-cpp_POSITION_INDEPENDENT_CODE ")
    if(NOT said STREQUAL "set(core-cpp_POSITION_INDEPENDENT_CODE ${wanted})")
        message(FATAL_ERROR "check-package: ${what}: the package should say ${wanted}, and has '${said}'")
    endif()
    message(STATUS "check-package: ${what}: ${wanted}, as expected")
endfunction()

# --- the MANIFEST -------------------------------------------------------------------------------

set(checkoutBuild "${WORK_DIR}/checkout-build")
core_cpp_package_configure("${SOURCE_DIR}" "${checkoutBuild}")
core_cpp_package_manifest("${checkoutBuild}" fromCheckout)

# Every file named, by the digest it has. Two that a build of core-cpp cannot do without, so that a
# list that lost a whole directory is seen whatever the format says.
foreach(path IN ITEMS CMakeLists.txt cmake/CoreCppModules.cmake src/core/Config.hpp.in src/core/net/EventLoop.hpp)
    file(SHA256 "${SOURCE_DIR}/${path}" hash)
    string(FIND "${fromCheckout}" "\n${hash}  ${path}\n" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "check-package: the MANIFEST does not list ${path} with ${hash}:\n${fromCheckout}")
    endif()
endforeach()

# What unpacking a release archive gives: the listed files, and a MANIFEST. That one is made up, so
# that a package which copied it would be caught.
set(archive "${WORK_DIR}/archive")
string(REGEX MATCHALL "[^\n]+" lines "${fromCheckout}")
foreach(line IN LISTS lines)
    if(line MATCHES "^[0-9a-f]+  (.+)$")
        set(path "${CMAKE_MATCH_1}")
        get_filename_component(directory "${archive}/${path}" DIRECTORY)
        file(COPY "${SOURCE_DIR}/${path}" DESTINATION "${directory}")
    endif()
endforeach()
file(WRITE "${archive}/MANIFEST" "# the archive's own\n")

set(archiveBuild "${WORK_DIR}/archive-build")
core_cpp_package_configure("${archive}" "${archiveBuild}" -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
core_cpp_package_manifest("${archiveBuild}" fromArchive)
if(NOT fromArchive STREQUAL fromCheckout)
    message(FATAL_ERROR "check-package: a checkout and an archive of the same files have different "
                        "MANIFESTs:\n${fromCheckout}\n---\n${fromArchive}")
endif()
message(STATUS "check-package: a checkout and an archive have the same MANIFEST")

# Each change is made after the configure and followed by a build alone.
set(edited "${archive}/src/core/log/LogStore.hpp")
file(APPEND "${edited}" "// edited\n")
core_cpp_package_manifest("${archiveBuild}" afterEdit)
file(SHA256 "${edited}" hash)
string(FIND "${afterEdit}" "\n${hash}  src/core/log/LogStore.hpp\n" at)
if(at EQUAL -1)
    message(FATAL_ERROR "check-package: the MANIFEST does not have the digest of a header edited after the configure")
endif()
# Copied rather than written back: file(WRITE) would write the host's line endings.
file(COPY_FILE "${SOURCE_DIR}/src/core/log/LogStore.hpp" "${edited}")

file(WRITE "${archive}/src/core/log/Added.hpp" "#pragma once\n")
core_cpp_package_manifest("${archiveBuild}" afterAdding)
if(NOT afterAdding MATCHES "  src/core/log/Added\\.hpp\n")
    message(FATAL_ERROR "check-package: the MANIFEST does not list a header added after the configure")
endif()

file(REMOVE "${archive}/src/core/log/Added.hpp")
core_cpp_package_manifest("${archiveBuild}" afterRestoring)
if(NOT afterRestoring STREQUAL fromArchive)
    message(FATAL_ERROR "check-package: the tree is what it was, and its MANIFEST is not:\n"
                        "${fromArchive}\n---\n${afterRestoring}")
endif()
message(STATUS "check-package: the MANIFEST follows an edit, an added and a removed file without a configure")

# --- position independence ----------------------------------------------------------------------

core_cpp_package_expect_pic("CMAKE_POSITION_INDEPENDENT_CODE unset" "${checkoutBuild}" FALSE)
core_cpp_package_expect_pic("CMAKE_POSITION_INDEPENDENT_CODE=ON" "${archiveBuild}" TRUE)

# A parent that sets the property on the targets themselves, after adding core-cpp: on every one, and
# on every one but one. Neither shows in the variable, which says the opposite in both. The parent
# adds core-cpp EXCLUDE_FROM_ALL, so what makes the MANIFEST there is that a library depends on it.
set(parent "${WORK_DIR}/parent")
file(WRITE "${parent}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.25...3.31)
project(core-cpp-package-parent LANGUAGES CXX)
set(CORE_CPP_INSTALL ON)
add_subdirectory("${CORE_CPP_SOURCE_DIR}" core-cpp EXCLUDE_FROM_ALL SYSTEM)
get_property(installed GLOBAL PROPERTY CORE_CPP_INSTALLED_TARGETS)
foreach(target IN LISTS installed)
    get_target_property(type ${target} TYPE)
    if(type STREQUAL "INTERFACE_LIBRARY")
        continue()
    endif()
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    get_target_property(dependencies ${target} MANUALLY_ADDED_DEPENDENCIES)
    if(NOT "core-cpp-manifest" IN_LIST dependencies)
        message(FATAL_ERROR "building ${target} does not write the MANIFEST")
    endif()
endforeach()
if(DEPENDENT_TARGET)
    set_target_properties(${DEPENDENT_TARGET} PROPERTIES POSITION_INDEPENDENT_CODE OFF)
endif()
]=])
core_cpp_package_configure("${parent}" "${WORK_DIR}/parent-all" "-DCORE_CPP_SOURCE_DIR=${SOURCE_DIR}")
core_cpp_package_expect_pic("the property ON for every target, the variable unset"
                            "${WORK_DIR}/parent-all/core-cpp" TRUE)
core_cpp_package_configure("${parent}" "${WORK_DIR}/parent-but-one" "-DCORE_CPP_SOURCE_DIR=${SOURCE_DIR}"
                           -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DDEPENDENT_TARGET=core-cpp-log)
core_cpp_package_expect_pic("the property OFF for one target, the variable ON"
                            "${WORK_DIR}/parent-but-one/core-cpp" FALSE)

message(STATUS "check-package: passed")
