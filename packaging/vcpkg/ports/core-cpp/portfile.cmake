# SPDX-License-Identifier: Apache-2.0
#
# core-cpp, built as the top-level project and installed by core_cpp_install() (core-cpp#5, #55).
#
# The source is the release tag that equals this port's version. CORE_CPP_VCPKG_SOURCE_DIR in the
# environment names a core-cpp source tree to build instead: how CI and a developer test the port
# against an unreleased tree. That tree's project() version must equal the port's, so a release that
# bumps one and not the other is refused here rather than packaged under the wrong number. vcpkg
# hashes the port files, not that tree, so install it with --editable, or a binary cache hands back
# a build of an older tree. On Windows vcpkg passes only the variables VCPKG_KEEP_ENV_VARS names
# into a port's build: set VCPKG_KEEP_ENV_VARS=CORE_CPP_VCPKG_SOURCE_DIR there too.
if(NOT "$ENV{CORE_CPP_VCPKG_SOURCE_DIR}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{CORE_CPP_VCPKG_SOURCE_DIR}" SOURCE_PATH)
    if(NOT EXISTS "${SOURCE_PATH}/CMakeLists.txt")
        message(FATAL_ERROR "CORE_CPP_VCPKG_SOURCE_DIR ('${SOURCE_PATH}') is not a core-cpp source tree.")
    endif()
    file(READ "${SOURCE_PATH}/CMakeLists.txt" top_level)
    if(NOT top_level MATCHES "project\\(core-cpp[ \t\r\n]+VERSION[ \t\r\n]+([0-9]+\\.[0-9]+\\.[0-9]+)")
        message(FATAL_ERROR "CORE_CPP_VCPKG_SOURCE_DIR ('${SOURCE_PATH}'): no project(core-cpp VERSION ...) in its CMakeLists.txt.")
    endif()
    if(NOT CMAKE_MATCH_1 STREQUAL VERSION)
        message(FATAL_ERROR "CORE_CPP_VCPKG_SOURCE_DIR ('${SOURCE_PATH}') is core-cpp ${CMAKE_MATCH_1}, and this port is "
                            "${VERSION}: set \"version\" in packaging/vcpkg/ports/core-cpp/vcpkg.json to the tree's.")
    endif()
    message(STATUS "core-cpp: building the source tree ${SOURCE_PATH} (CORE_CPP_VCPKG_SOURCE_DIR), not the tag v${VERSION}")
else()
    vcpkg_from_github(
        OUT_SOURCE_PATH SOURCE_PATH
        REPO contour-terminal/core-cpp
        REF "v${VERSION}"
        SHA512 5741f092c0d6b9eef7accf95652188489d244b0f16a096d197fc3404600c8e49f50aa9e14184a3066d3d6f418acfdb925a3d7f4a050994e933bc8b39b245aea3
        HEAD_REF master
    )
endif()

# Each feature is one of core-cpp's options (docs/getting-started/options.md). core::tui_output links
# core::base alone and needs no dependency, so it is always built.
vcpkg_check_features(OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        tui-core CORE_CPP_WITH_TUI_CORE
        tui CORE_CPP_WITH_TUI
        images CORE_CPP_WITH_IMAGES
        tls CORE_CPP_WITH_TLS
        tracy CORE_CPP_WITH_TRACY
        testing CORE_CPP_CATCH2_MAIN
)

# A dynamic triplet gets core-cpp's DLLs and shared objects: CORE_CPP_BUILD_SHARED, not
# BUILD_SHARED_LIBS, is core-cpp's switch.
set(build_shared OFF)
if(VCPKG_LIBRARY_LINKAGE STREQUAL "dynamic")
    set(build_shared ON)
endif()

# Every dependency comes from vcpkg, never fetched (CORE_CPP_FETCH_DEPS=OFF): a missing one is a
# configure error naming the option that needed it. USE_COMPILER_CACHE=OFF keeps the build free of
# whatever compiler cache the machine has. libsystemd (CORE_CPP_WITH_SYSTEMD, Linux) is off: core-cpp
# finds it with pkg-config and links it by path, which the installed package cannot relocate.
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${FEATURE_OPTIONS}
        -DCORE_CPP_TESTING=OFF
        -DCORE_CPP_FETCH_DEPS=OFF
        -DCORE_CPP_INSTALL=ON
        -DCORE_CPP_BUILD_EXAMPLES=OFF
        -DCORE_CPP_PEDANTIC=OFF
        -DCORE_CPP_WERROR=OFF
        -DCORE_CPP_CLANG_TIDY=OFF
        -DCORE_CPP_WITH_TUI_OUTPUT=ON
        -DCORE_CPP_WITH_FS=ON
        -DCORE_CPP_WITH_HTTP=ON
        -DCORE_CPP_WITH_TEXT=OFF
        -DCORE_CPP_WITH_SYSTEMD=OFF
        "-DCORE_CPP_BUILD_SHARED=${build_shared}"
        -DUSE_COMPILER_CACHE=OFF
    MAYBE_UNUSED_VARIABLES
        CORE_CPP_WITH_SYSTEMD
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME core-cpp CONFIG_PATH lib/cmake/core-cpp)
vcpkg_copy_pdbs()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share")

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE" "${SOURCE_PATH}/NOTICE")
