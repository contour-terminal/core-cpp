// SPDX-License-Identifier: Apache-2.0
//
// The child posix/TerminationRequests_test.cpp runs to see a process end while it still holds
// signals: it takes them the way its first argument names, returns from main without giving them
// back, and must exit 0. Static destruction then runs with a live claim, and releasing it must not
// touch a registry that was destroyed first.
//
// A child rather than the test process itself, because what is under test is the process's own exit.
#include <core/net/EventLoop.hpp>
#include <core/net/IoBackend.hpp>
#include <core/net/TerminationRequests.hpp>
#include <core/platform/SignalHandler.hpp>

#include <memory>
#include <span>
#include <string_view>
#include <tuple>

namespace
{
// The exit codes, as the test reads them.
constexpr auto Usage = 2;       ///< No argument, or one this child does not know.
constexpr auto SetupFailed = 3; ///< The signals could not be taken.

/// A callback that records nothing; SignalHandler::initialize takes one.
class SilentSignalCallback final: public core::platform::SignalCallback
{
  public:
    void onSigchld() override {}
    void onSigtstp() override {}
    void onSigcont() override {}
};

/// Outlives main, as a Shell an `std::exit` leaves alive would: its claim is released, if at all,
/// by static destruction.
SilentSignalCallback callback;

/// The backend and loop a namespace-scope TerminationRequests needs; both outlive it.
std::unique_ptr<core::net::IoBackend> backend;
std::unique_ptr<core::net::EventLoop> loop;

/// Alive at exit, destroyed by static destruction.
std::unique_ptr<core::net::ITerminationRequests> requests;
} // namespace

int main(int argc, char** argv)
{
    auto const arguments = std::span { argv, static_cast<std::size_t>(argc) };
    if (arguments.size() != 2)
        return Usage;
    auto const mode = std::string_view { arguments[1] };
    if (mode == "signal-handler")
    {
        // Never restored: the claim it took is still held when main returns.
        std::ignore = core::platform::SignalHandler::initialize(&callback);
        return 0;
    }
    if (mode == "termination-requests")
    {
        backend = core::net::makeDefaultBackend().value();
        loop = std::make_unique<core::net::EventLoop>(*backend);
        auto made = core::net::makeTerminationRequests(*loop);
        if (!made)
            return SetupFailed;
        requests = std::move(*made);
        return 0;
    }
    return Usage;
}
