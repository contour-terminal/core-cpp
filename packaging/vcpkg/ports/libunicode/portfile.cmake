# SPDX-License-Identifier: Apache-2.0
#
# libunicode, for core-cpp's TUI (core::tui_core). An overlay port beside core-cpp's because the vcpkg
# registry has none; it leaves this repository once libunicode has a port of its own upstream.
#
# Static only: libunicode marks no symbol for export, so a Windows DLL of it would export nothing and
# have no import library. core-cpp's own CPM row pins BUILD_SHARED_LIBS OFF for the same library.
vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO contour-terminal/libunicode
    REF "v${VERSION}"
    SHA512 43e031e79bc683e291d6a658888051d33db6254f315e7fb015446ef945954d8e174150b9a8529394b4155a5efc35b135967bdc42159ffb8682a1ccefc57a6a05
    HEAD_REF master
)

# libunicode generates its tables at build time from the Unicode Character Database, which its own
# configure would download from www.unicode.org. vcpkg downloads it instead -- checked, cached and
# available offline -- and hands the extracted directory over, so libunicode's configure fetches
# nothing. The version and the archive are the ones libunicode 0.9.3 pins (UCD 17.0.0, the MD5 its
# CMakeLists.txt checks).
set(ucd_version "17.0.0")
vcpkg_download_distfile(UCD_ZIP
    URLS "https://www.unicode.org/Public/${ucd_version}/ucd/UCD.zip"
    FILENAME "unicode-ucd-${ucd_version}.zip"
    SHA512 34bf4f3760b72f34d31b9135820458a92efc01be4e068446031849ba8e36b9e30adecb2b7721239441cc026e70a33ad780a753464a6a635cea222c34767755d6
)
set(ucd_dir "${CURRENT_BUILDTREES_DIR}/ucd-${ucd_version}")
file(REMOVE_RECURSE "${ucd_dir}")
file(ARCHIVE_EXTRACT INPUT "${UCD_ZIP}" DESTINATION "${ucd_dir}")

# The table generator is built for the target and run during the build, so the host must be able to
# execute what the target triplet builds: a cross build to an architecture the host cannot run (x64
# to arm64 Windows, say) fails there. A host-built generator is libunicode's to offer first.
# PEDANTIC_COMPILER is libunicode's warning set, which is not this build's to satisfy.
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DLIBUNICODE_BUILD_STATIC=ON
        -DLIBUNICODE_TESTING=OFF
        -DLIBUNICODE_BENCHMARK=OFF
        -DLIBUNICODE_TOOLS=OFF
        -DLIBUNICODE_EXAMPLES=OFF
        -DLIBUNICODE_INSTALL_CMAKE_FILES=ON
        "-DLIBUNICODE_UCD_VERSION=${ucd_version}"
        "-DLIBUNICODE_UCD_DIR=${ucd_dir}"
        -DPEDANTIC_COMPILER=OFF
        -DPEDANTIC_COMPILER_WERROR=OFF
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME libunicode CONFIG_PATH lib/cmake/libunicode)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share")

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
