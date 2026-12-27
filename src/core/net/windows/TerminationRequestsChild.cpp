// SPDX-License-Identifier: Apache-2.0
//
// The child windows/TerminationRequests_test.cpp sends Ctrl-Break to: it starts termination
// requests, says "ready" on stdout, waits for one request, bounded, and exits with a code that
// names what it received.
//
// A child rather than the test process itself, because a console control event reaches every
// process of the console group it is sent to: started with CREATE_NEW_PROCESS_GROUP, this child is
// a group of its own, so the Ctrl-Break reaches it and not ctest.
#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/IoBackend.hpp>
#include <core/net/TerminationRequests.hpp>
#include <core/net/testing/CoroTestSupport.hpp>

#include <chrono>
#include <cstdio>
#include <expected>
#include <optional>
#include <utility>

namespace
{
// The exit codes, as the test reads them. A request's is `Received` plus its value.
constexpr auto SetupFailed = 2; ///< The factory refused.
constexpr auto TimedOut = 3;    ///< No request within the bound.
constexpr auto WaitFailed = 4;  ///< The wait answered an error.
constexpr auto Received = 10;   ///< The base of a received request's code.

core::async::Task<void> awaitInto(
    core::net::ITerminationRequests* requests,
    std::optional<std::expected<core::net::TerminationRequest, core::net::NetError>>* out)
{
    auto answer = co_await requests->waitForRequest();
    *out = std::move(answer);
}
} // namespace

int main()
{
    auto const backend = core::net::makeDefaultBackend().value();
    auto loop = core::net::EventLoop { *backend };
    auto requests = core::net::makeTerminationRequests(loop);
    if (!requests)
        return SetupFailed;
    std::fputs("ready\n", stdout);
    std::fflush(stdout);

    auto answer = std::optional<std::expected<core::net::TerminationRequest, core::net::NetError>> {};
    if (!core::net::testing::blockOnWithin(
            loop, awaitInto(requests->get(), &answer), std::chrono::seconds { 10 }))
        return TimedOut;
    if (!answer || !answer->has_value())
        return WaitFailed;
    return Received + static_cast<int>(**answer);
}
