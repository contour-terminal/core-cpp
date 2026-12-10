// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatures.hpp>

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>

using core::CpuFeature;
using core::detectCpuFeatures;

namespace
{

/// The kernel's own reading of the CPU: the tokens of the first line of `/proc/cpuinfo` that starts
/// with @p label, or nothing where the file or the line is not there. An x86 kernel names that line
/// `flags` and an arm64 one `Features`, so each case asks for its own and finds nothing on the other.
/// @param label The line's label.
/// @return The flag tokens.
[[nodiscard]] std::set<std::string> kernelCpuFlags(std::string_view label)
{
    auto cpuinfo = std::ifstream { "/proc/cpuinfo" };
    auto line = std::string {};
    while (std::getline(cpuinfo, line))
    {
        if (!line.starts_with(label))
            continue;
        auto const colon = line.find(':');
        if (colon == std::string::npos)
            return {};
        auto tokens = std::istringstream { line.substr(colon + 1) };
        auto flags = std::set<std::string> {};
        auto token = std::string {};
        while (tokens >> token)
            flags.insert(token);
        return flags;
    }
    return {};
}

} // namespace

// Compared with a reader that is not the one under test, and never with the architecture this test
// was compiled for: an expectation taken from the build agrees with an implementation taken from the
// build on every machine, whatever either says about the CPU.

TEST_CASE("detectCpuFeatures agrees with the Linux kernel's reading of an x86 CPU", "[base][cpufeatures]")
{
    auto const flags = kernelCpuFlags("flags");

    // The positive control: every x86-64 CPU has SSE2, so a flag set without it is not an x86
    // kernel's reading, and every comparison below would agree with nothing. That is what an arm64
    // kernel looks like.
    if (!flags.contains("sse2"))
        SKIP("no x86 flags line in /proc/cpuinfo: not an x86 kernel, so there is no second reader to compare "
             "with");

    auto const features = detectCpuFeatures();
    CHECK(features.test(CpuFeature::X86Sha) == flags.contains("sha_ni"));
    CHECK(features.test(CpuFeature::X86Ssse3) == flags.contains("ssse3"));
    CHECK(features.test(CpuFeature::X86Sse41) == flags.contains("sse4_1"));
    CHECK_FALSE(features.test(CpuFeature::ArmSha2));
}

TEST_CASE("detectCpuFeatures agrees with the Linux kernel's reading of an arm64 CPU", "[base][cpufeatures]")
{
    auto const flags = kernelCpuFlags("Features");

    // The positive control: Linux requires Advanced SIMD of every arm64 CPU it runs on, so a
    // `Features` line without `asimd` is not an arm64 kernel's.
    if (!flags.contains("asimd"))
        SKIP("no arm64 Features line in /proc/cpuinfo: not an arm64 kernel, so there is no second reader to "
             "compare with");

    auto const features = detectCpuFeatures();
    CHECK(features.test(CpuFeature::ArmSha2) == flags.contains("sha2"));
    CHECK_FALSE(features.test(CpuFeature::X86Sha));
    CHECK_FALSE(features.test(CpuFeature::X86Ssse3));
    CHECK_FALSE(features.test(CpuFeature::X86Sse41));
}
