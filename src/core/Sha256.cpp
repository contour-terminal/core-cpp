// SPDX-License-Identifier: Apache-2.0
#include <core/Sha256.hpp>

#include <core/Assert.hpp>
#include <core/CpuFeatures.hpp>
#include <core/Ranges.hpp>

// The architecture is the compiler's to say (a universal macOS build compiles this file once for each),
// so each hardware engine is compiled where the compiler targets its architecture, and nowhere else.
#if defined(_M_X64) || defined(__x86_64__)
    #include <immintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
    #include <arm_neon.h>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>

namespace core
{

namespace
{
    using detail::sha256::RoundConstants;
    using detail::sha256::State;

    /// An engine's code: compresses whole blocks into the running state.
    using CompressBlocksFunction = void (*)(State& state, std::span<std::byte const> blocks) noexcept;

    /// The portable engine, block by block: the same code a constant expression runs.
    /// @param state The running state.
    /// @param blocks A whole number of 64-byte blocks.
    void compressBlocksPortable(State& state, std::span<std::byte const> blocks) noexcept
    {
        for (auto const index: std::views::iota(std::size_t { 0 }, blocks.size() / Sha256::BlockSize))
            detail::sha256::compressBlock(
                state, blocks.subspan(index * Sha256::BlockSize).first<Sha256::BlockSize>());
    }

#if defined(_M_X64) || defined(__x86_64__)
    // Asked for per function, never by a global -m flag (.agent/rules/build-and-toolchain.md,
    // instruction-set extensions), and called only after sha256EngineRunsOn() said yes. cl needs no
    // attribute: its intrinsics are always available.
    #if defined(__GNUC__) || defined(__clang__)
        #define CORE_SHA256_X86_TARGET __attribute__((target("sha,ssse3,sse4.1")))
    #else
        #define CORE_SHA256_X86_TARGET
    #endif

    /// One of a block's four message vectors, in the byte order SHA-256 reads.
    /// @param block The 64-byte block.
    /// @param index Which of its four 16-byte quarters.
    /// @return The four words as one vector.
    [[nodiscard]] CORE_SHA256_X86_TARGET __m128i loadWordsX86(std::span<std::byte const> block,
                                                              std::size_t index) noexcept
    {
        // SHA-256 reads its words big-endian; x86 loads them little-endian.
        auto const byteSwap = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
        auto words = __m128i {};
        std::memcpy(&words, block.subspan(index * 16, 16).data(), sizeof(words));
        return _mm_shuffle_epi8(words, byteSwap);
    }

    /// The x86 SHA extensions, in Intel's SHA-NI construction: `sha256rnds2` performs two rounds,
    /// the message expansion is `sha256msg1` then `sha256msg2`, and the state is held as the two
    /// lanes that instruction wants, ABEF and CDGH, for the whole run of blocks.
    /// @param state The running state.
    /// @param blocks A whole number of 64-byte blocks.
    CORE_SHA256_X86_TARGET void compressBlocksX86ShaNi(State& state,
                                                       std::span<std::byte const> blocks) noexcept
    {
        auto high = __m128i {};
        auto low = __m128i {};
        std::memcpy(&high, state.data(), sizeof(high));
        std::memcpy(&low, std::span { state }.subspan(4).data(), sizeof(low));
        high = _mm_shuffle_epi32(high, 0xB1); // CDAB
        low = _mm_shuffle_epi32(low, 0x1B);   // HGFE
        auto abef = _mm_alignr_epi8(high, low, 8);
        auto cdgh = _mm_blend_epi16(low, high, 0xF0);

        for (auto const blockIndex: std::views::iota(std::size_t { 0 }, blocks.size() / Sha256::BlockSize))
        {
            auto const block = blocks.subspan(blockIndex * Sha256::BlockSize, Sha256::BlockSize);

            // The message schedule as a window of four vectors of four words each: the block's own
            // sixteen words first, then each vector expanded from the four before it.
            auto w0 = loadWordsX86(block, 0);
            auto w1 = loadWordsX86(block, 1);
            auto w2 = loadWordsX86(block, 2);
            auto w3 = loadWordsX86(block, 3);

            auto const savedAbef = abef;
            auto const savedCdgh = cdgh;
            for (auto const index: std::views::iota(std::size_t { 0 }, RoundConstants.size() / 4))
            {
                auto constants = __m128i {};
                std::memcpy(
                    &constants, std::span { RoundConstants }.subspan(index * 4, 4).data(), sizeof(constants));
                auto const message = _mm_add_epi32(w0, constants);
                cdgh = _mm_sha256rnds2_epu32(cdgh, abef, message);
                abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(message, 0x0E));

                auto const next = _mm_sha256msg2_epu32(
                    _mm_add_epi32(_mm_sha256msg1_epu32(w0, w1), _mm_alignr_epi8(w3, w2, 4)), w3);
                w0 = w1;
                w1 = w2;
                w2 = w3;
                w3 = next;
            }
            abef = _mm_add_epi32(abef, savedAbef);
            cdgh = _mm_add_epi32(cdgh, savedCdgh);
        }

        auto const feba = _mm_shuffle_epi32(abef, 0x1B);
        auto const dchg = _mm_shuffle_epi32(cdgh, 0xB1);
        high = _mm_blend_epi16(feba, dchg, 0xF0); // DCBA
        low = _mm_alignr_epi8(dchg, feba, 8);     // HGFE
        std::memcpy(state.data(), &high, sizeof(high));
        std::memcpy(std::span { state }.subspan(4).data(), &low, sizeof(low));
    }

    #undef CORE_SHA256_X86_TARGET

    constexpr CompressBlocksFunction X86ShaNiBlocks = &compressBlocksX86ShaNi;
#else
    constexpr CompressBlocksFunction X86ShaNiBlocks = nullptr;
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
    // Asked for per function, for the x86 engine's reason, and asked for even where the default
    // target has sha2, as Apple's does: an explicit -march=armv8-a refuses the intrinsics otherwise.
    // GCC's aarch64 attribute takes an extension as `+sha2`, clang the feature name; cl needs none.
    #ifdef __clang__
        #define CORE_SHA256_ARM_TARGET __attribute__((target("sha2")))
    #elifdef __GNUC__
        #define CORE_SHA256_ARM_TARGET __attribute__((target("+sha2")))
    #else
        #define CORE_SHA256_ARM_TARGET
    #endif

    /// One of a block's four message vectors, in the byte order SHA-256 reads.
    /// @param block The 64-byte block.
    /// @param index Which of its four 16-byte quarters.
    /// @return The four words as one vector.
    [[nodiscard]] CORE_SHA256_ARM_TARGET uint32x4_t loadWordsArm(std::span<std::byte const> block,
                                                                 std::size_t index) noexcept
    {
        auto bytes = std::array<std::uint8_t, 16> {};
        std::memcpy(bytes.data(), block.subspan(index * 16, 16).data(), bytes.size());
        return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(bytes.data())));
    }

    /// The ARMv8 SHA-256 instructions: `sha256h` and `sha256h2` perform four rounds between them,
    /// and the message expansion is `sha256su0` then `sha256su1`.
    /// @param state The running state.
    /// @param blocks A whole number of 64-byte blocks.
    CORE_SHA256_ARM_TARGET void compressBlocksArmSha2(State& state,
                                                      std::span<std::byte const> blocks) noexcept
    {
        auto abcd = vld1q_u32(state.data());
        auto efgh = vld1q_u32(std::span { state }.subspan(4).data());

        for (auto const blockIndex: std::views::iota(std::size_t { 0 }, blocks.size() / Sha256::BlockSize))
        {
            auto const block = blocks.subspan(blockIndex * Sha256::BlockSize, Sha256::BlockSize);

            // The same window of four message vectors as the x86 engine's.
            auto w0 = loadWordsArm(block, 0);
            auto w1 = loadWordsArm(block, 1);
            auto w2 = loadWordsArm(block, 2);
            auto w3 = loadWordsArm(block, 3);

            auto const savedAbcd = abcd;
            auto const savedEfgh = efgh;
            for (auto const index: std::views::iota(std::size_t { 0 }, RoundConstants.size() / 4))
            {
                auto const message =
                    vaddq_u32(w0, vld1q_u32(std::span { RoundConstants }.subspan(index * 4, 4).data()));
                auto const abcdBefore = abcd;
                abcd = vsha256hq_u32(abcd, efgh, message);
                efgh = vsha256h2q_u32(efgh, abcdBefore, message);

                auto const next = vsha256su1q_u32(vsha256su0q_u32(w0, w1), w2, w3);
                w0 = w1;
                w1 = w2;
                w2 = w3;
                w3 = next;
            }
            abcd = vaddq_u32(abcd, savedAbcd);
            efgh = vaddq_u32(efgh, savedEfgh);
        }

        vst1q_u32(state.data(), abcd);
        vst1q_u32(std::span { state }.subspan(4).data(), efgh);
    }

    #undef CORE_SHA256_ARM_TARGET

    constexpr CompressBlocksFunction ArmSha2Blocks = &compressBlocksArmSha2;
#else
    constexpr CompressBlocksFunction ArmSha2Blocks = nullptr;
#endif

    /// One engine: its name, what it needs of the CPU, and its code, which is null where this build
    /// does not carry it.
    struct EngineRow
    {
        Sha256Engine engine;
        std::string_view name;
        CpuFeatures needs;
        CompressBlocksFunction compressBlocks;
    };

    /// Every engine, in enumerator order. The hardware engines follow `Portable` in the order
    /// `selectSha256Engine()` prefers them; a build carries at most one.
    constexpr auto EngineRows = std::array<EngineRow, static_cast<std::size_t>(Sha256Engine::Last)> {
        EngineRow { .engine = Sha256Engine::Portable,
                    .name = "portable",
                    .needs = CpuFeatures {},
                    .compressBlocks = &compressBlocksPortable },
        EngineRow { .engine = Sha256Engine::X86ShaNi,
                    .name = "x86-sha-ni",
                    .needs = CpuFeatures { CpuFeature::X86Sha, CpuFeature::X86Ssse3, CpuFeature::X86Sse41 },
                    .compressBlocks = X86ShaNiBlocks },
        EngineRow { .engine = Sha256Engine::ArmSha2,
                    .name = "arm-sha2",
                    .needs = CpuFeatures { CpuFeature::ArmSha2 },
                    .compressBlocks = ArmSha2Blocks },
    };
    // The extent is the enumerator's count, so a forgotten row is a zero row, at the wrong position.
    static_assert(std::ranges::all_of(std::views::iota(std::size_t { 0 }, EngineRows.size()),
                                      [](std::size_t index) {
                                          return EngineRows[index].engine == static_cast<Sha256Engine>(index);
                                      }),
                  "EngineRows holds one row per Sha256Engine, in enumerator order");

    /// The row for @p engine, through which every engine-taking function reaches the table.
    /// @param engine The engine; `Last` is a count, not an engine, and passing it is a programmer error.
    /// @return Its row.
    [[nodiscard]] EngineRow const& rowOf(Sha256Engine engine) noexcept
    {
        Require(engine < Sha256Engine::Last);
        return EngineRows[static_cast<std::size_t>(engine)];
    }

    /// Whether @p row can run on a CPU offering @p features.
    /// @param row The engine's row.
    /// @param features What the CPU offers.
    /// @return True when this build carries the engine and the CPU has what it needs.
    [[nodiscard]] bool runsOn(EngineRow const& row, CpuFeatures features) noexcept
    {
        return row.compressBlocks != nullptr && features.contains(row.needs);
    }

    /// This process's CPU, read once: its features cannot change while the process runs.
    /// @return What the CPU offers.
    [[nodiscard]] CpuFeatures processCpuFeatures() noexcept
    {
        static auto const features = detectCpuFeatures();
        return features;
    }

    /// The code of the process's engine, looked up once.
    /// @return The function that compresses on `activeSha256Engine()`.
    [[nodiscard]] CompressBlocksFunction activeCompressBlocks() noexcept
    {
        static auto const compress = rowOf(activeSha256Engine()).compressBlocks;
        return compress;
    }
} // namespace

std::string_view sha256EngineName(Sha256Engine engine) noexcept
{
    return rowOf(engine).name;
}

bool sha256EngineRunsOn(Sha256Engine engine, CpuFeatures features) noexcept
{
    return runsOn(rowOf(engine), features);
}

Sha256Engine selectSha256Engine(CpuFeatures features) noexcept
{
    auto const* const hardware =
        findIfOrNull(std::span { EngineRows }.subspan(1),
                     [features](EngineRow const& row) { return runsOn(row, features); });
    return hardware != nullptr ? hardware->engine : Sha256Engine::Portable;
}

Sha256Engine activeSha256Engine() noexcept
{
    static auto const active = selectSha256Engine(processCpuFeatures());
    return active;
}

std::optional<Sha256> Sha256::withEngine(Sha256Engine engine) noexcept
{
    if (!sha256EngineRunsOn(engine, processCpuFeatures()))
        return std::nullopt;
    return Sha256 { engine };
}

void detail::sha256::compressBlocks(std::optional<Sha256Engine> engine,
                                    State& state,
                                    std::span<std::byte const> blocks) noexcept
{
    auto const compress = engine.has_value() ? rowOf(*engine).compressBlocks : activeCompressBlocks();
    compress(state, blocks);
}

} // namespace core
