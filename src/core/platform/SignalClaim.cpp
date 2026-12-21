// SPDX-License-Identifier: Apache-2.0
#include <core/platform/SignalClaim.hpp>

#include <algorithm>
#include <mutex>
#include <set>
#include <utility>

namespace core::platform
{

namespace
{
    /// The signals every live claim holds together. Function-local, so its construction is ordered
    /// before any use from another translation unit's static initializer.
    struct Registry
    {
        std::mutex mutex;
        std::set<int> claimed;
    };

    /// @return The registry, which is never destroyed. A claim may outlive every ordinary static: a
    ///         @c SignalHandler never restored, or termination requests alive when the process exits,
    ///         release theirs during static destruction, in an order no translation unit controls, and
    ///         a destroyed registry's mutex refuses the lock (`mutex lock failed`, an abort at exit).
    [[nodiscard]] Registry& registry()
    {
        // Leaked on purpose, the one way to outlive every claim; the process's end reclaims it.
        static auto& instance = *new Registry {};
        return instance;
    }
} // namespace

std::expected<SignalClaim, int> SignalClaim::acquire(std::span<int const> signals)
{
    auto wanted = std::vector<int>(signals.begin(), signals.end());
    std::ranges::sort(wanted);
    auto const [first, last] = std::ranges::unique(wanted);
    wanted.erase(first, last);

    auto& shared = registry();
    auto const lock = std::scoped_lock { shared.mutex };
    for (auto const signal: signals)
        if (shared.claimed.contains(signal))
            return std::unexpected(signal);
    shared.claimed.insert(wanted.begin(), wanted.end());
    return SignalClaim { std::move(wanted) };
}

bool SignalClaim::isClaimed(int signal)
{
    auto& shared = registry();
    auto const lock = std::scoped_lock { shared.mutex };
    return shared.claimed.contains(signal);
}

SignalClaim::SignalClaim(std::vector<int> signals) noexcept: _signals { std::move(signals) }
{
}

SignalClaim::SignalClaim(SignalClaim&& other) noexcept: _signals { std::exchange(other._signals, {}) }
{
}

SignalClaim& SignalClaim::operator=(SignalClaim&& other) noexcept
{
    if (this != &other)
    {
        release();
        _signals = std::exchange(other._signals, {});
    }
    return *this;
}

SignalClaim::~SignalClaim()
{
    release();
}

bool SignalClaim::holds(int signal) const noexcept
{
    return std::ranges::binary_search(_signals, signal);
}

void SignalClaim::release() noexcept
{
    if (_signals.empty())
        return;
    auto& shared = registry();
    auto const lock = std::scoped_lock { shared.mutex };
    for (auto const signal: _signals)
        shared.claimed.erase(signal);
    _signals.clear();
}

} // namespace core::platform
