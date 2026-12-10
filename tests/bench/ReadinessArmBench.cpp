// SPDX-License-Identifier: Apache-2.0
//
// What arming one more registration costs a readiness backend that already holds N armed ones: the
// benchmark behind core-cpp#76, where epoll's and kqueue's arm() scanned every registration for one on
// the same descriptor, so the cost grew with the connections a server held, not with its request rate.
//
// A program, not a test: it reports and asserts nothing. For each N it arms N pipes' read ends, then
// times attach + setInterest(Read) + setInterest(None) + detach of one more descriptor, many times, and
// prints the median and best nanoseconds per cycle over the repetitions:
//
//   core-cpp-bench-readiness-arm [cycles] [repetitions]
//
// Only the platform's own readiness backends (epoll on Linux, kqueue on macOS and the BSDs) and poll
// are measured; the process's descriptor limit is raised to its hard limit first, and an N that does not
// fit is skipped by name.
#include <core/net/IoBackend.hpp>

#include <sys/resource.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <unistd.h>

namespace
{

using Clock = std::chrono::steady_clock;

/// A backend measured, by name.
struct MeasuredBackend
{
    core::net::BackendKind kind; ///< Which.
    std::string_view name;       ///< What the report calls it.
};

constexpr auto Backends = std::to_array<MeasuredBackend>({
    { .kind = core::net::BackendKind::Epoll, .name = "epoll" },
    { .kind = core::net::BackendKind::Kqueue, .name = "kqueue" },
    { .kind = core::net::BackendKind::Poll, .name = "poll" },
});

/// The registrations already armed when one more is timed.
constexpr auto ResidentCounts = std::to_array<std::size_t>({ 10, 100, 1'000, 10'000 });

/// A pipe, both ends closed with it.
class Pipe
{
  public:
    Pipe() noexcept
    {
        if (::pipe(_ends.data()) != 0)
            _ends = { -1, -1 };
    }
    Pipe(Pipe const&) = delete;
    Pipe(Pipe&& other) noexcept: _ends { std::exchange(other._ends, { -1, -1 }) } {}
    Pipe& operator=(Pipe const&) = delete;
    Pipe& operator=(Pipe&&) = delete;
    ~Pipe()
    {
        for (auto const end: _ends)
            if (end >= 0)
                ::close(end);
    }
    [[nodiscard]] bool valid() const noexcept { return _ends[0] >= 0; }
    [[nodiscard]] int readEnd() const noexcept { return _ends[0]; }

  private:
    std::array<int, 2> _ends {};
};

/// @return The descriptors this process may hold, after raising the soft limit to the hard one.
std::size_t raiseDescriptorLimit()
{
    auto limit = rlimit {};
    if (::getrlimit(RLIMIT_NOFILE, &limit) != 0)
        return 0;
    auto raised = limit;
    raised.rlim_cur = std::min<rlim_t>(limit.rlim_max, 65'536);
    if (::setrlimit(RLIMIT_NOFILE, &raised) == 0)
        limit = raised;
    return static_cast<std::size_t>(limit.rlim_cur);
}

/// Nanoseconds per attach + arm + disarm + detach cycle of one more descriptor, or none where it failed.
std::optional<double> measureCycle(core::net::IoBackend& backend, int descriptor, std::size_t cycles)
{
    auto handler = core::net::ReadinessHandler { .handle = descriptor };
    auto const start = Clock::now();
    for ([[maybe_unused]] auto const cycle: std::views::iota(std::size_t { 0 }, cycles))
    {
        if (!backend.attach(handler) || !backend.setInterest(handler, core::net::Interest::Read)
            || !backend.setInterest(handler, core::net::Interest::None))
            return std::nullopt;
        backend.detach(handler);
    }
    auto const elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start);
    return elapsed.count() / static_cast<double>(cycles);
}

std::size_t argument(std::span<char const* const> arguments, std::size_t index, std::size_t fallback)
{
    if (arguments.size() <= index)
        return fallback;
    auto value = fallback;
    auto const text = std::string_view { arguments[index] };
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

} // namespace

int main(int argc, char const* argv[])
{
    auto const arguments = std::span<char const* const> { argv, static_cast<std::size_t>(argc) };
    auto const cycles = argument(arguments, 1, 20'000);
    auto const repetitions = std::max<std::size_t>(1, argument(arguments, 2, 5));
    auto const descriptors = raiseDescriptorLimit();
    std::printf("readiness arm: %zu cycles x %zu repetitions, descriptor limit %zu\n",
                cycles,
                repetitions,
                descriptors);
    for (auto const& measured: Backends)
    {
        auto backend = core::net::makeBackend(measured.kind);
        if (!backend)
            continue;
        for (auto const resident: ResidentCounts)
        {
            if (2 * resident + 64 > descriptors)
            {
                std::printf("  %-7.*s N=%6zu  skipped: needs %zu descriptors\n",
                            static_cast<int>(measured.name.size()),
                            measured.name.data(),
                            resident,
                            2 * resident + 64);
                continue;
            }
            auto pipes = std::vector<Pipe> {};
            auto handlers = std::vector<core::net::ReadinessHandler>(resident);
            pipes.reserve(resident + 1);
            auto armed = true;
            for (auto const index: std::views::iota(std::size_t { 0 }, resident))
            {
                pipes.emplace_back();
                handlers[index].handle = pipes.back().readEnd();
                armed = armed && pipes.back().valid() && backend->attach(handlers[index])
                        && backend->setInterest(handlers[index], core::net::Interest::Read);
            }
            pipes.emplace_back();
            auto samples = std::vector<double> {};
            for ([[maybe_unused]] auto const repetition: std::views::iota(std::size_t { 0 }, repetitions))
                if (auto const sample =
                        armed ? measureCycle(*backend, pipes.back().readEnd(), cycles) : std::nullopt)
                    samples.push_back(*sample);
            for (auto& handler: handlers)
                backend->detach(handler);
            if (samples.empty())
            {
                std::printf("  %-7.*s N=%6zu  failed\n",
                            static_cast<int>(measured.name.size()),
                            measured.name.data(),
                            resident);
                continue;
            }
            std::ranges::sort(samples);
            std::printf("  %-7.*s N=%6zu  median %9.1f ns  best %9.1f ns per cycle\n",
                        static_cast<int>(measured.name.size()),
                        measured.name.data(),
                        resident,
                        samples[samples.size() / 2],
                        samples.front());
        }
    }
    return 0;
}
