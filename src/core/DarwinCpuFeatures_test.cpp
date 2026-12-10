// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatures.hpp>

#include <catch2/catch_test_macros.hpp>

#include <sys/sysctl.h>

#include <array>
#include <cstdio>
#include <memory>
#include <set>
#include <sstream>
#include <string>

using core::CpuFeature;
using core::detectCpuFeatures;

namespace
{

/// What the `sysctl` tool answers for @p name: a second reader of the same facts, in a process of
/// its own, so a mistake in how core-cpp asks the kernel cannot agree with itself.
/// @param name The sysctl name.
/// @return Its value's words, or nothing where the name is unknown here.
[[nodiscard]] std::set<std::string> sysctlTool(std::string const& name)
{
    auto const command = "/usr/sbin/sysctl -n " + name + " 2>/dev/null";
    auto const pipe = std::unique_ptr<FILE, decltype(&::pclose)> { ::popen(command.c_str(), "r"), &::pclose };
    if (!pipe)
        return {};
    auto output = std::string {};
    auto chunk = std::array<char, 256> {};
    while (std::fgets(chunk.data(), static_cast<int>(chunk.size()), pipe.get()) != nullptr)
        output += chunk.data();
    auto words = std::set<std::string> {};
    auto tokens = std::istringstream { output };
    auto word = std::string {};
    while (tokens >> word)
        words.insert(word);
    return words;
}

/// Whether this process runs translated, an x86-64 process under Rosetta on arm64. Asked of a key
/// the implementation does not read.
/// @return True under Rosetta.
[[nodiscard]] bool processIsTranslated()
{
    auto translated = 0;
    auto size = sizeof(translated);
    return ::sysctlbyname("sysctl.proc_translated", &translated, &size, nullptr, 0) == 0 && translated == 1;
}

} // namespace

TEST_CASE("detectCpuFeatures agrees with macOS's reading of an arm64 CPU", "[base][cpufeatures]")
{
    // Only Apple silicon has the key; an Intel Mac answers nothing.
    auto const reported = sysctlTool("hw.optional.arm.FEAT_SHA256");
    if (!reported.contains("0") && !reported.contains("1"))
        SKIP("hw.optional.arm.FEAT_SHA256 is unknown here: not Apple silicon");

    auto const features = detectCpuFeatures();
    if (processIsTranslated())
    {
        // An x86-64 process under Rosetta runs no ARM instruction, whatever the machine offers.
        CHECK_FALSE(features.test(CpuFeature::ArmSha2));
        return;
    }
    CHECK(features.test(CpuFeature::ArmSha2) == reported.contains("1"));
    CHECK_FALSE(features.test(CpuFeature::X86Sha));
    CHECK_FALSE(features.test(CpuFeature::X86Ssse3));
    CHECK_FALSE(features.test(CpuFeature::X86Sse41));
}

TEST_CASE("detectCpuFeatures agrees with macOS's reading of an x86 CPU", "[base][cpufeatures]")
{
    // machdep.cpu.features is the kernel's rendering of CPUID leaf 1, which an Intel Mac and an
    // x86-64 process under Rosetta both answer; a native arm64 process does not have it. Every x86-64
    // CPU has SSE2, so its absence means there is nothing to compare with.
    auto const leaf1 = sysctlTool("machdep.cpu.features");
    if (!leaf1.contains("SSE2"))
        SKIP("machdep.cpu.features is unknown here: this process does not run x86 code");

    auto const features = detectCpuFeatures();
    CHECK(features.test(CpuFeature::X86Ssse3) == leaf1.contains("SSSE3"));
    CHECK(features.test(CpuFeature::X86Sse41) == leaf1.contains("SSE4.1"));
    CHECK_FALSE(features.test(CpuFeature::ArmSha2));

    // Leaf 7, where the SHA extensions are, is rendered by an Intel Mac's kernel, and not under
    // Rosetta, which offers no SHA extensions.
    auto const leaf7 = sysctlTool("machdep.cpu.leaf7_features");
    if (leaf7.empty())
        CHECK_FALSE(features.test(CpuFeature::X86Sha));
    else
        CHECK(features.test(CpuFeature::X86Sha) == leaf7.contains("SHA"));
}
