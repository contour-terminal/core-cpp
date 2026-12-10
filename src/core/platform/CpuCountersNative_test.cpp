// SPDX-License-Identifier: Apache-2.0
#include <core/platform/CpuCounters.hpp>
#include <core/platform/PlatformTestSupport.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

using core::platform::AllCpuCounters;
using core::platform::CpuCounter;
using core::platform::CpuCounterSample;
using core::platform::ICpuCounterSource;
using core::platform::makeDefaultCpuCounterSource;
using core::platform::measure;
using core::platform::toString;

namespace
{

constexpr std::uint64_t Iterations = 20'000'000;

/// How many blocks are measured: each a small/large pair and then a large/small one. Odd, so the median is
/// one block's own ratio; five, because one slowed stretch can reach across a block boundary, where two small
/// runs stand side by side, and bias the two blocks it touches -- which three blocks could not outvote.
constexpr auto Blocks = 5;

/// Runs a loop whose every iteration writes a volatile, so no compiler can remove or fold it.
void spin(std::uint64_t iterations)
{
    std::uint64_t volatile sink = 0;
    for (auto const index: std::views::iota(std::uint64_t { 0 }, iterations))
        sink = sink + index;
}

/// Which run of a pair comes first.
enum class PairOrder : std::uint8_t
{
    SmallFirst, ///< The work, then twice it.
    LargeFirst, ///< Twice the work, then the work.
};

/// How much a measure grew when the work doubled: the median, over several blocks, of a block's ratio, which
/// is the geometric mean of its two pairs' ratios of the large run's count over the small run's: one pair
/// measured small then large, the other large then small, each back to back.
///
/// **Back to back, and compared within the pair.** A count of constant-rate ticks (Windows'
/// QueryProcessCycleTime) and a count of core cycles both measure how long the work took, not how much there
/// was, and how long it takes moves with what the rest of the machine is doing -- a busy SMT sibling, a
/// frequency step, a hypervisor taking the vCPU away. On a shared CI runner, with ctest running other test
/// binaries alongside, such a condition can last as long as all the small runs together. Taking the least of
/// all the small runs and then the least of all the large runs therefore compared two different stretches of
/// time: measured that way on `windows (cl-release-tls)`, reference cycles: a ratio of 1.26. A pair is two
/// adjacent runs, so both see the same conditions unless a change falls between them, and the median
/// discards the blocks a change did split.
///
/// **Both orders, in each block.** A load that changes steadily over the whole measurement -- falling while
/// ctest finishes other binaries -- slows every pair's first run against its second, so pairs all measured
/// small then large all read low together, and no median of them helps (core-cpp#145: 1.28 on `windows
/// (cl-release)`). The same trend makes a large-then-small pair read high by the same factor, so the
/// geometric mean of the two cancels it.
///
/// A pair in which the measure is absent (Linux drops one the kernel multiplexed away meanwhile) makes its
/// block not take part; when no block reports it, the source broke its promise and the case fails here.
/// @param source The source under test.
/// @param counter The measure.
/// @param work Performs the given number of iterations of work.
/// @return The median block ratio.
double scalingOf(ICpuCounterSource& source,
                 CpuCounter counter,
                 std::function<void(std::uint64_t)> const& work)
{
    // One pair's ratio, large over small, measured in the order asked: std::nullopt where a run lacks it.
    auto const pairRatio = [&](PairOrder order) -> std::optional<double> {
        auto const run = [&](std::uint64_t iterations) {
            return measure(source, [&] { work(iterations); }).get(counter);
        };
        auto const smallFirst = order == PairOrder::SmallFirst;
        auto const first = run(smallFirst ? Iterations : 2 * Iterations);
        auto const second = run(smallFirst ? 2 * Iterations : Iterations);
        auto const small = smallFirst ? first : second;
        auto const large = smallFirst ? second : first;
        if (!small || !large)
            return std::nullopt;
        CAPTURE(toString(counter), *small, *large);
        REQUIRE(*small > 0);
        REQUIRE(*large > 0);
        return static_cast<double>(*large) / static_cast<double>(*small);
    };
    auto ratios = std::vector<double> {};
    for ([[maybe_unused]] auto const block: std::views::iota(0, Blocks))
    {
        auto const forward = pairRatio(PairOrder::SmallFirst);
        auto const backward = pairRatio(PairOrder::LargeFirst);
        if (!forward || !backward)
            continue;
        ratios.push_back(std::sqrt(*forward * *backward));
    }
    INFO(toString(counter) << " is supported, yet none of " << Blocks << " blocks reported it");
    REQUIRE_FALSE(ratios.empty());
    std::ranges::sort(ratios);
    return ratios[ratios.size() / 2];
}

/// The smallest growth a measure must show when the work doubles.
double requiredRatio(CpuCounter counter)
{
    return counter == CpuCounter::Instructions ? 1.8 : 1.3;
}

/// A machine that counts reference cycles for the work it is given, at a cost the test chooses per run --
/// so a scenario says what each run of work costs and when, whatever order the runs are measured in.
class SimulatedSource final: public ICpuCounterSource
{
  public:
    /// What one run of work counts.
    /// @param iterations The work the run was given.
    /// @param run The run's position among all runs on this source, from 0.
    using Cost = std::function<std::uint64_t(std::uint64_t iterations, int run)>;

    /// @param cost What each run of work counts.
    explicit SimulatedSource(Cost cost): _cost { std::move(cost) } {}

    [[nodiscard]] CpuCounterSample read() override
    {
        auto sample = CpuCounterSample {};
        sample.set(CpuCounter::ReferenceCycles, _count);
        return sample;
    }

    [[nodiscard]] std::string_view unavailableReason(CpuCounter counter) const noexcept override
    {
        return counter == CpuCounter::ReferenceCycles ? std::string_view {} : "simulated: unsupported";
    }

    [[nodiscard]] std::string_view note() const noexcept override { return {}; }

    /// Performs one run of work: advances the count by what the scenario says this run costs.
    /// @param iterations The work.
    void work(std::uint64_t iterations) { _count += _cost(iterations, _runs++); }

  private:
    Cost _cost;
    std::uint64_t _count = 0;
    int _runs = 0;
};

} // namespace

TEST_CASE("supported measures grow with the work", "[cpucounters]")
{
    if (core::platform::test::runsUnderWine())
        SKIP("wine reports the cycle counters supported but reads them as 0");
    auto const source = makeDefaultCpuCounterSource();
    auto anySupported = false;
    for (auto const counter: AllCpuCounters)
        anySupported = anySupported || source->supports(counter);
    if (!anySupported)
        SKIP(source->unavailableReason(CpuCounter::Instructions));

    for (auto const counter: AllCpuCounters)
    {
        if (!source->supports(counter))
            continue;
        auto const ratio = scalingOf(*source, counter, spin);
        CAPTURE(toString(counter), ratio);
        CHECK(ratio >= requiredRatio(counter));
    }
}

TEST_CASE("the scaling check survives a slowed stretch of runs, not a counter that does not scale",
          "[cpucounters]")
{
    // 100 ticks per Iterations of work, except that the first three runs were slowed by 1.6x -- the ratio
    // CI saw. Measured all small runs first and all large ones after, those three are three small runs:
    // least small 160, least large 200, a ratio of 1.25 and a failure. In blocks, the slowdown covers the
    // first block's first pair whole and splits its second; the other blocks are untouched, so the median
    // is 2.
    SECTION("a slowed stretch")
    {
        constexpr auto SlowedRuns = 3;
        auto source = SimulatedSource { [](std::uint64_t iterations, int run) {
            auto const ticks = 100 * iterations / Iterations;
            return run < SlowedRuns ? ticks * 16 / 10 : ticks;
        } };
        CHECK(scalingOf(source, CpuCounter::ReferenceCycles, [&](std::uint64_t n) { source.work(n); })
              == 2.0);
    }
    // A stretch slowed by 2.5x over runs 3 and 4: the last run of the first block and the first of the
    // second, two small runs side by side. Both blocks read low (1.27 each); with three blocks that was the
    // median and a failure, with five the three untouched blocks outvote them.
    SECTION("a slowed stretch across a block boundary")
    {
        auto source = SimulatedSource { [](std::uint64_t iterations, int run) {
            auto const ticks = 100 * iterations / Iterations;
            return run == 3 || run == 4 ? ticks * 25 / 10 : ticks;
        } };
        CHECK(scalingOf(source, CpuCounter::ReferenceCycles, [&](std::uint64_t n) { source.work(n); })
              == 2.0);
    }
    // A load falling throughout (core-cpp#145): each run costs 0.625 of the one before, so a pair measured
    // small then large reads 2 * 0.625 = 1.25 -- every one of them, a failure for any median of such pairs.
    // Its large-then-small partner reads 2 / 0.625 = 3.2, and the block's geometric mean is the true 2.
    SECTION("a load falling throughout")
    {
        auto source = SimulatedSource { [](std::uint64_t iterations, int run) {
            auto const ticks =
                1'000'000.0 * static_cast<double>(iterations) / static_cast<double>(Iterations);
            return static_cast<std::uint64_t>(std::llround(ticks * std::pow(0.625, run)));
        } };
        auto const ratio =
            scalingOf(source, CpuCounter::ReferenceCycles, [&](std::uint64_t n) { source.work(n); });
        CHECK(ratio >= requiredRatio(CpuCounter::ReferenceCycles));
        CHECK(std::abs(ratio - 2.0) < 0.01);
    }
    // A counter that reports the same however much work it is given must still fail.
    SECTION("a counter that does not scale")
    {
        auto source = SimulatedSource { [](std::uint64_t, int) { return std::uint64_t { 100 }; } };
        CHECK(scalingOf(source, CpuCounter::ReferenceCycles, [&](std::uint64_t n) { source.work(n); })
              < requiredRatio(CpuCounter::ReferenceCycles));
    }
}
