// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatures.hpp>

#include <catch2/catch_test_macros.hpp>

using core::CpuFeature;
using core::CpuFeatures;
using core::detectCpuFeatures;

// What every system can check without a second reader. The comparisons with the operating system's
// own reading of the CPU are in the per-system tests beside the per-system sources
// (LinuxCpuFeatures_test.cpp, DarwinCpuFeatures_test.cpp).

TEST_CASE("detectCpuFeatures reports the extensions of one instruction set", "[base][cpufeatures]")
{
    // A process executes one instruction set, the one it was compiled for, so the features of the
    // other cannot both be reported: an x86-64 process under emulation on arm64 runs x86-64 code,
    // whatever the machine underneath offers.
    auto const features = detectCpuFeatures();
    auto const x86 = CpuFeatures { CpuFeature::X86Sha, CpuFeature::X86Ssse3, CpuFeature::X86Sse41 };
    auto const arm = CpuFeatures { CpuFeature::ArmSha2 };
    CHECK_FALSE((features.any(x86) && features.any(arm)));
}

TEST_CASE("detectCpuFeatures answers the same every time", "[base][cpufeatures]")
{
    // A CPU's features do not change while a process runs, which is what lets the SHA-256 engine be
    // chosen once (core::activeSha256Engine()).
    CHECK(detectCpuFeatures() == detectCpuFeatures());
}
