// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// `SignalClaim`: which part of a process owns which signal.
///
/// A signal's disposition is process-wide, so two handlers for one signal do not compose: the
/// second `sigaction` silently replaces the first, and whichever installed last decides what the
/// signal does. A claim makes that a refusal instead. @c SignalHandler claims the job-control
/// signals it handles, and SIGINT when it is free; @c core::net::makeTerminationRequests claims
/// SIGINT and SIGTERM, and refuses to start while either has another owner.

#include <core/platform/PlatformExport.hpp>

#include <expected>
#include <span>
#include <vector>

namespace core::platform
{

/// Ownership of a set of signals, held until destruction. Movable, not copyable.
class CORE_PLATFORM_API SignalClaim
{
  public:
    /// Claims every signal of @p signals, or none of them.
    /// @param signals The signal numbers (`SIGINT`, ...). A number repeated is claimed once.
    /// @return The claim; or, as the error, the first signal of @p signals that another claim holds.
    [[nodiscard]] static std::expected<SignalClaim, int> acquire(std::span<int const> signals);

    /// @param signal A signal number.
    /// @return Whether any live claim holds @p signal.
    [[nodiscard]] static bool isClaimed(int signal);

    SignalClaim(SignalClaim const&) = delete;
    SignalClaim& operator=(SignalClaim const&) = delete;
    /// Takes over the signals @p other holds; @p other is left holding none.
    /// @param other The claim to move from.
    SignalClaim(SignalClaim&& other) noexcept;

    /// Releases the signals this claim holds, then takes over those @p other holds; @p other is
    /// left holding none.
    /// @param other The claim to move from.
    /// @return This claim.
    SignalClaim& operator=(SignalClaim&& other) noexcept;

    /// Releases the signals this claim holds.
    ~SignalClaim();

    /// @param signal A signal number.
    /// @return Whether THIS claim holds @p signal.
    [[nodiscard]] bool holds(int signal) const noexcept;

  private:
    explicit SignalClaim(std::vector<int> signals) noexcept;

    /// Gives the signals back to the registry, leaving this claim empty.
    void release() noexcept;

    std::vector<int> _signals; ///< What this claim holds; empty once moved from.
};

} // namespace core::platform
