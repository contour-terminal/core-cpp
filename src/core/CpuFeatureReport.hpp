// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// The operating-system half of `<core/CpuFeatures.hpp>`: one definition per system, chosen by the
/// table in `src/core/CMakeLists.txt`.
///
/// Private to core::base: listed under SOURCES, not HEADERS, and not for a consumer to include.

#include <core/CpuFeatures.hpp>

namespace core::detail
{

/// The arm64 CPU's features as the operating system reports them.
///
/// Compiled into every build of its system, x86-64 ones too, because which architecture a
/// translation unit is for is the compiler's to say, not CMake's (a universal macOS build compiles
/// each source twice). A build for another architecture reports nothing: an x86-64 process cannot
/// execute an ARM instruction, whatever the machine underneath offers.
/// @return The features; nothing where this build is not for arm64, or the system does not say.
[[nodiscard]] CpuFeatures armCpuFeaturesTheSystemReports() noexcept;

} // namespace core::detail
