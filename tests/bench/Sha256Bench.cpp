// SPDX-License-Identifier: Apache-2.0
//
// SHA-256 throughput per engine (core::Sha256Engine): the benchmark behind the CHANGELOG's numbers
// for the hardware engines.
//
// A program, not a test: it reports and asserts nothing ctest could judge. Build it Release, and run
// it pinned and unloaded where the figure matters:
//
//   core-cpp-bench-sha256 [milliseconds-per-figure] [repetitions]
//
// Every engine is named in its line, and one this build or this CPU cannot run is reported as
// skipped, by name, rather than left out: a table that listed only the engines that ran would read
// the same as one where the hardware engine was never tried. Each engine's digest is compared with
// the portable engine's before it is timed, so a rate is never reported for a wrong result.
//
// For each payload size, a figure is the bytes hashed (update() and finish() on a fresh hasher) per
// second of wall time over a run of at least the given milliseconds; the median and the best of the
// repetitions are printed. HMAC is not measured: it is two hashes over the message's length, so the
// per-engine hash rate is the figure that transfers.
#include <core/Sha256.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{

/// The payload sizes measured: one block, a page, and two bulk sizes.
constexpr auto PayloadSizes = std::array<std::size_t, 4> {
    64,
    4096,
    std::size_t { 1 } << 20U,
    std::size_t { 8 } << 20U,
};

/// @p payload's digest on a copy of @p prototype, so every call starts from a fresh hasher.
/// @param prototype A fresh hasher on the engine to measure.
/// @param payload The message.
/// @return The digest.
[[nodiscard]] core::Sha256::Digest digestOf(core::Sha256 prototype,
                                            std::span<std::byte const> payload) noexcept
{
    prototype.update(payload);
    return prototype.finish();
}

/// Hashes @p payload repeatedly for at least @p budget, and reports the rate.
/// @param prototype A fresh hasher on the engine to measure.
/// @param payload The message.
/// @param budget The least wall time to measure over.
/// @param checksum Every digest's first byte is added in, and the total printed, so the hashing
///                 cannot be optimised away.
/// @return Megabytes (10^6 bytes) per second.
[[nodiscard]] double megabytesPerSecond(core::Sha256 const& prototype,
                                        std::span<std::byte const> payload,
                                        std::chrono::nanoseconds budget,
                                        std::uint64_t& checksum)
{
    auto rounds = std::uint64_t { 0 };
    auto const start = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::nanoseconds { 0 };
    while (elapsed < budget)
    {
        // A batch between clock reads, so a 64-byte figure is not the clock's cost.
        for ([[maybe_unused]] auto const round: std::views::iota(0, 64))
            checksum += std::to_integer<std::uint64_t>(digestOf(prototype, payload)[0]);
        rounds += 64;
        elapsed = std::chrono::steady_clock::now() - start;
    }
    auto const bytes = static_cast<double>(rounds * payload.size());
    return bytes / 1e6 / std::chrono::duration<double>(elapsed).count();
}

/// @return @p text as a number, or @p fallback where it is not one.
template <typename T>
[[nodiscard]] T numberOr(std::string_view text, T fallback)
{
    auto value = T {};
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc {} && end == text.data() + text.size() ? value : fallback;
}

} // namespace

int main(int argc, char** argv)
{
    auto const args = std::span { argv, static_cast<std::size_t>(argc) };
    auto const budget = std::chrono::milliseconds { args.size() > 1 ? numberOr(args[1], 300) : 300 };
    auto const repetitions = args.size() > 2 ? numberOr(args[2], 5) : 5;

    // std::format rather than std::println: <print> is newer than some libc++ this builds with.
    std::fputs(std::format("sha256 bench: process engine {}; {} ms per figure, {} repetitions\n",
                           core::sha256EngineName(core::activeSha256Engine()),
                           budget.count(),
                           repetitions)
                   .c_str(),
               stdout);

    auto exitCode = 0;
    auto checksum = std::uint64_t { 0 };
    for (auto const size: PayloadSizes)
    {
        // Not a repeated byte: an input of one value is the case an engine that mishandles its
        // message schedule could still get right.
        auto payload = std::vector<std::byte>(size);
        for (auto const index: std::views::iota(std::size_t { 0 }, size))
            payload[index] = static_cast<std::byte>(((index * 131U) + 7U) & 0xFFU);
        auto const portable = digestOf(*core::Sha256::withEngine(core::Sha256Engine::Portable), payload);

        for (auto const engineIndex:
             std::views::iota(std::size_t { 0 }, static_cast<std::size_t>(core::Sha256Engine::Last)))
        {
            auto const engine = static_cast<core::Sha256Engine>(engineIndex);
            auto const name = core::sha256EngineName(engine);
            auto const hasher = core::Sha256::withEngine(engine);
            if (!hasher.has_value())
            {
                std::fputs(
                    std::format("{:>10} {:>8} B  skipped: this build or this CPU cannot run it\n", name, size)
                        .c_str(),
                    stdout);
                continue;
            }
            if (digestOf(*hasher, payload) != portable)
            {
                std::fputs(std::format("{:>10} {:>8} B  WRONG DIGEST: not measured\n", name, size).c_str(),
                           stdout);
                exitCode = 1;
                continue;
            }

            auto rates = std::vector<double> {};
            for ([[maybe_unused]] auto const repetition: std::views::iota(0, repetitions))
                rates.push_back(megabytesPerSecond(*hasher, payload, budget, checksum));
            std::ranges::sort(rates);
            std::fputs(std::format("{:>10} {:>8} B  median {:9.1f} MB/s  best {:9.1f} MB/s\n",
                                   name,
                                   size,
                                   rates[rates.size() / 2],
                                   rates.back())
                           .c_str(),
                       stdout);
        }
    }
    std::fputs(std::format("checksum {}\n", checksum).c_str(), stdout);
    return exitCode;
}
