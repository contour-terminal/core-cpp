// SPDX-License-Identifier: Apache-2.0
//
// Termination requests: what holds on every platform. The cases that deliver a real signal are in
// posix/TerminationRequests_test.cpp; the Windows console's are in windows/.
#include <core/async/Cancellation.hpp>
#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/IoBackend.hpp>
#include <core/net/TerminationRequests.hpp>
#include <core/net/testing/CoroTestSupport.hpp>
#include <core/platform/SignalClaim.hpp>
#include <core/platform/SignalHandler.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <csignal>
#include <memory>
#include <tuple>

using core::net::EventLoop;
using core::net::TerminationRequest;
using core::net::TerminationSetupError;

namespace
{
/// A loop over the platform's default backend, kept alive with it.
struct Loop
{
    std::unique_ptr<core::net::IoBackend> backend = core::net::makeDefaultBackend().value();
    EventLoop loop { *backend };
};

/// A callback that records nothing; SignalHandler::initialize takes one.
class SilentSignalCallback final: public core::platform::SignalCallback
{
  public:
    void onSigchld() override {}
    void onSigtstp() override {}
    void onSigcont() override {}
};

/// Puts SignalHandler back, however the case leaves.
struct RestoreSignals
{
    ~RestoreSignals() { core::platform::SignalHandler::restore(); }
};

/// What one wait ended with.
enum class WaitEnd : std::uint8_t
{
    Pending = 0, ///< It has not ended.
    Answered,    ///< With a request or an error.
    Cancelled,   ///< With async::OperationCancelled.
};

/// Awaits one request and records how the wait ended.
core::async::Task<void> recordWait(core::net::ITerminationRequests* requests, WaitEnd* end)
{
    try
    {
        auto const answer = co_await requests->waitForRequest();
        std::ignore = answer;
        *end = WaitEnd::Answered;
    }
    catch (core::async::OperationCancelled const&)
    {
        *end = WaitEnd::Cancelled;
    }
}
} // namespace

TEST_CASE("TerminationRequests.toString names every request", "[net][termination]")
{
    CHECK(core::net::toString(TerminationRequest::Interrupt) == "interrupt");
    CHECK(core::net::toString(TerminationRequest::Terminate) == "terminate");
    CHECK(core::net::toString(TerminationRequest::ConsoleClose) == "console close");
}

TEST_CASE("TerminationRequests.onePerProcess", "[net][termination]")
{
    auto loop = Loop {};
    auto first = core::net::makeTerminationRequests(loop.loop);
    REQUIRE(first.has_value());

    auto const second = core::net::makeTerminationRequests(loop.loop);
    REQUIRE_FALSE(second.has_value());
    CHECK(second.error() == TerminationSetupError::AlreadyHandled);

    // Released with the first: a later one starts.
    first->reset();
    auto const third = core::net::makeTerminationRequests(loop.loop);
    CHECK(third.has_value());
}

TEST_CASE("TerminationRequests.refusesWhatSignalHandlerHolds", "[net][termination]")
{
    auto loop = Loop {};
    auto callback = SilentSignalCallback {};
    auto const restore = RestoreSignals {};
    std::ignore = core::platform::SignalHandler::initialize(&callback);
    REQUIRE(core::platform::SignalHandler::holds(SIGINT));

    auto const refused = core::net::makeTerminationRequests(loop.loop);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error() == TerminationSetupError::AlreadyHandled);

    core::platform::SignalHandler::restore();
    auto const accepted = core::net::makeTerminationRequests(loop.loop);
    REQUIRE(accepted.has_value());
    CHECK(core::platform::SignalClaim::isClaimed(SIGINT));
    CHECK(core::platform::SignalClaim::isClaimed(SIGTERM));

    // The partition from the other side: SignalHandler keeps its job-control signals, not SIGINT.
    std::ignore = core::platform::SignalHandler::initialize(&callback);
    CHECK_FALSE(core::platform::SignalHandler::holds(SIGINT));
}

TEST_CASE("TerminationRequests.stopCancels", "[net][termination]")
{
    auto loop = Loop {};
    auto requests = core::net::makeTerminationRequests(loop.loop);
    REQUIRE(requests.has_value());

    // The deadline wins and stops the wait; recordWait swallows the cancellation, so the bound
    // reports nothing distinctive, and what the wait ended with is the assertion.
    auto end = WaitEnd::Pending;
    std::ignore = core::net::testing::blockOnWithin(
        loop.loop, recordWait(requests->get(), &end), std::chrono::milliseconds { 50 });
    CHECK(end == WaitEnd::Cancelled);
}
