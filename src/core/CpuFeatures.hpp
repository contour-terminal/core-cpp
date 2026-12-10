// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// The instruction-set extensions this process's CPU offers, as far as core-cpp needs to know, and
/// the one function that asks the CPU.

#include <core/BaseExport.hpp>
#include <core/Flags.hpp>

#include <cstdint>

namespace core
{

/// One instruction-set extension a core-cpp engine can use. The values are bits, so any combination
/// is one `CpuFeatures`.
enum class CpuFeature : std::uint8_t
{
    None = 0,               ///< No extension.
    X86Ssse3 = 0b0000'0001, ///< SSSE3, which the x86 SHA-256 engine needs to reorder bytes.
    X86Sse41 = 0b0000'0010, ///< SSE4.1, which the x86 SHA-256 engine needs for its blends.
    X86Sha = 0b0000'0100,   ///< The x86 SHA extensions (SHA-NI).
    ArmSha2 = 0b0000'1000,  ///< The ARMv8 SHA-256 instructions (FEAT_SHA256).
};

/// A set of instruction-set extensions: what a CPU offers, or what an engine needs.
using CpuFeatures = Flags<CpuFeature>;

/// Asks this process's CPU which of the extensions in `CpuFeature` it offers.
///
/// **The one ambient read of the CPU, and a stated exception to injecting every ambient resource.**
/// A CPU's features do not change while a process runs, so the answer cannot go stale. The exception
/// is the read only: every decision made from it is a pure function of a `CpuFeatures` value
/// (`core::selectSha256Engine()`), so a test hands that function any combination and exercises
/// every branch on one machine, whatever its CPU.
///
/// It answers what *this process* can execute, which is decided by the architecture it was compiled
/// for: an x86-64 process under emulation on arm64 (Rosetta, Windows on ARM) runs x86-64 code, and
/// CPUID there reports what the emulator offers. So the architecture is read from the compiler, and
/// never from the machine.
///
/// x86-64 asks CPUID, on every operating system. arm64 asks the operating system, because the
/// registers that hold the answer are privileged there: `sysctlbyname()` on macOS, `getauxval()` on
/// Linux, `elf_aux_info()` on FreeBSD and `IsProcessorFeaturePresent()` on Windows. Every other
/// combination reports nothing, so the portable code runs there: correct, only slower.
/// @return What the CPU offers; nothing where this build cannot ask.
[[nodiscard]] CORE_BASE_API CpuFeatures detectCpuFeatures() noexcept;

} // namespace core
