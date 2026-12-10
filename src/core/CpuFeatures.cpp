// SPDX-License-Identifier: Apache-2.0
#include <core/CpuFeatures.hpp>

#include <core/CpuFeatureReport.hpp>

// x86-64 asks CPUID itself. GCC and Clang (clang-cl too) ship <cpuid.h>; MSVC has the intrinsic in
// <intrin.h> instead. ARM64EC defines _M_X64 as well and would take this branch; no preset builds it.
#if defined(_M_X64) || defined(__x86_64__)
    #if __has_include(<cpuid.h>)
        #include <cpuid.h>
    #else
        #include <intrin.h>
    #endif
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

namespace core
{

#if defined(_M_X64) || defined(__x86_64__)
namespace
{
    /// The four registers one CPUID query answers in, in that order.
    struct CpuidRegisters
    {
        std::uint32_t eax = 0;
        std::uint32_t ebx = 0;
        std::uint32_t ecx = 0;
        std::uint32_t edx = 0;
    };

    /// One feature, as a bit of one register of one CPUID leaf, subleaf 0.
    struct CpuidFeatureBit
    {
        std::uint32_t leaf;
        std::uint32_t CpuidRegisters::* reg;
        std::uint32_t bit;
        CpuFeature feature;
    };

    /// Every x86 feature core-cpp asks about, grouped by leaf so that each leaf is queried once.
    constexpr auto CpuidFeatureBits = std::array {
        CpuidFeatureBit { .leaf = 1, .reg = &CpuidRegisters::ecx, .bit = 9, .feature = CpuFeature::X86Ssse3 },
        CpuidFeatureBit {
            .leaf = 1, .reg = &CpuidRegisters::ecx, .bit = 19, .feature = CpuFeature::X86Sse41 },
        CpuidFeatureBit { .leaf = 7, .reg = &CpuidRegisters::ebx, .bit = 29, .feature = CpuFeature::X86Sha },
    };
    static_assert(std::ranges::is_sorted(CpuidFeatureBits, {}, &CpuidFeatureBit::leaf));

    /// Queries one CPUID leaf, subleaf 0, unchecked: the caller compares the leaf with the highest
    /// one the CPU supports first.
    /// @param leaf The leaf.
    /// @return Its registers.
    [[nodiscard]] CpuidRegisters cpuid(std::uint32_t leaf) noexcept
    {
    #if __has_include(<cpuid.h>)
        auto registers = CpuidRegisters {};
        __cpuid_count(leaf, 0, registers.eax, registers.ebx, registers.ecx, registers.edx);
        return registers;
    #else
        auto registers = std::array<int, 4> {};
        __cpuidex(registers.data(), static_cast<int>(leaf), 0);
        return std::bit_cast<CpuidRegisters>(registers);
    #endif
    }

    /// What CPUID says this x86-64 CPU offers.
    /// @return The features.
    [[nodiscard]] CpuFeatures x86CpuFeatures() noexcept
    {
        // A leaf above the highest one the CPU supports answers with the highest leaf's data on
        // Intel, which would read an unrelated register as a feature.
        auto const highestLeaf = cpuid(0).eax;
        auto features = CpuFeatures {};
        auto queriedLeaf = std::uint32_t { 0 };
        auto registers = CpuidRegisters {};
        for (auto const& row: CpuidFeatureBits)
        {
            if (row.leaf > highestLeaf)
                continue;
            if (row.leaf != queriedLeaf)
            {
                registers = cpuid(row.leaf);
                queriedLeaf = row.leaf;
            }
            if (((registers.*row.reg >> row.bit) & 1U) != 0)
                features.enable(row.feature);
        }
        return features;
    }
} // namespace
#else
namespace
{
    /// Nothing: this build is not for x86-64, so it executes no x86 instruction.
    /// @return No features.
    [[nodiscard]] CpuFeatures x86CpuFeatures() noexcept
    {
        return {};
    }
} // namespace
#endif

CpuFeatures detectCpuFeatures() noexcept
{
    // Each half reports nothing on the other architecture, so the union is the answer on both.
    return x86CpuFeatures() | detail::armCpuFeaturesTheSystemReports();
}

} // namespace core
