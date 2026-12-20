// SPDX-License-Identifier: Apache-2.0
#include <core/platform/SignalClaim.hpp>
#include <core/platform/SignalHandler.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <csignal>
#include <tuple>
#include <utility>

using core::platform::SignalClaim;
using core::platform::SignalHandler;

namespace
{
/// A callback that records nothing; initialize() takes one.
class SilentSignalCallback final: public core::platform::SignalCallback
{
  public:
    void onSigchld() override {}
    void onSigtstp() override {}
    void onSigcont() override {}
};

/// Puts the process-wide signal state back, however the case leaves.
struct RestoreSignals
{
    ~RestoreSignals() { SignalHandler::restore(); }
};
} // namespace

TEST_CASE("a signal has one claim at a time, and a claim is all or nothing", "[platform][signal]")
{
    auto const interrupt = std::array { SIGINT };
    auto first = SignalClaim::acquire(interrupt);
    REQUIRE(first.has_value());
    CHECK(first->holds(SIGINT));
    CHECK(SignalClaim::isClaimed(SIGINT));

    // SIGTERM is free and SIGINT is not: neither is taken.
    auto const both = std::array { SIGTERM, SIGINT };
    auto const second = SignalClaim::acquire(both);
    REQUIRE_FALSE(second.has_value());
    CHECK(second.error() == SIGINT);
    CHECK_FALSE(SignalClaim::isClaimed(SIGTERM));

    // A move carries the claim, and the moved-from object releases nothing.
    auto moved = std::move(*first);
    CHECK(moved.holds(SIGINT));
    CHECK(SignalClaim::isClaimed(SIGINT));
    first = SignalClaim::acquire(std::array { SIGTERM });
    REQUIRE(first.has_value());
    CHECK(SignalClaim::isClaimed(SIGINT));

    {
        auto const released = std::move(moved);
    }
    CHECK_FALSE(SignalClaim::isClaimed(SIGINT));
    CHECK(SignalClaim::isClaimed(SIGTERM));
}

TEST_CASE("SignalHandler leaves SIGINT to its owner and keeps the rest", "[platform][signal]")
{
    auto callback = SilentSignalCallback {};
    auto const restore = RestoreSignals {};

    SECTION("with SIGINT free, the handler holds it")
    {
        std::ignore = SignalHandler::initialize(&callback);
        CHECK(SignalHandler::holds(SIGINT));
        CHECK(SignalClaim::isClaimed(SIGINT));
        SignalHandler::restore();
        CHECK_FALSE(SignalHandler::holds(SIGINT));
        CHECK_FALSE(SignalClaim::isClaimed(SIGINT));
    }

    SECTION("with SIGINT claimed, the handler holds only what is left")
    {
        auto const owner = SignalClaim::acquire(std::array { SIGINT });
        REQUIRE(owner.has_value());
        std::ignore = SignalHandler::initialize(&callback);
        CHECK_FALSE(SignalHandler::holds(SIGINT));
#ifndef _WIN32
        CHECK(SignalHandler::holds(SIGCHLD));
#endif
        SignalHandler::restore();
        CHECK(SignalClaim::isClaimed(SIGINT));
    }
}
