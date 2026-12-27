// SPDX-License-Identifier: Apache-2.0
//
// Termination requests on POSIX, with real signals: raised in this thread, sent to a thread that
// existed before the factory ran, and the dispositions put back afterwards.
#include <core/async/Cancellation.hpp>
#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/IoBackend.hpp>
#include <core/net/TerminationRequests.hpp>
#include <core/net/testing/CoroTestSupport.hpp>

#include <catch2/catch_test_macros.hpp>

#include <sys/wait.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <expected>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include <pthread.h>
#include <spawn.h>

using core::net::EventLoop;
using core::net::ITerminationRequests;
using core::net::NetError;
using core::net::TerminationRequest;

namespace
{
/// How long a case waits for a request a signal has already been sent for.
constexpr auto RequestDeadline = std::chrono::seconds { 5 };

/// A loop over the platform's default backend, kept alive with it.
struct Loop
{
    std::unique_ptr<core::net::IoBackend> backend = core::net::makeDefaultBackend().value();
    EventLoop loop { *backend };
};

/// Awaits one request into @p out.
core::async::Task<void> awaitInto(ITerminationRequests* requests,
                                  std::optional<std::expected<TerminationRequest, NetError>>* out)
{
    auto answer = co_await requests->waitForRequest();
    *out = std::move(answer);
}

/// Waits, bounded by @c RequestDeadline, for the next request.
/// @return The request; empty if none came in time or the wait failed.
[[nodiscard]] std::optional<TerminationRequest> nextRequest(EventLoop& loop, ITerminationRequests& requests)
{
    auto answer = std::optional<std::expected<TerminationRequest, NetError>> {};
    auto const finished =
        core::net::testing::blockOnWithin(loop, awaitInto(&requests, &answer), RequestDeadline);
    if (!finished || !answer.has_value() || !answer->has_value())
        return std::nullopt;
    return **answer;
}

/// Raises @p signal once the wait has parked, a turn later.
core::async::Task<void> raiseLater(EventLoop* loop, int signal)
{
    co_await loop->delay(std::chrono::milliseconds { 10 });
    std::ignore = ::raise(signal);
}

/// A handler with nothing to do, whose address says "the disposition the test installed".
extern "C" void sentinelHandler(int /*signal*/)
{
}

/// Runs posix/ExitWithClaimsChild.cpp in @p mode and waits for it.
/// @return Its exit code; empty if it did not start or did not exit normally (a signal: an abort).
[[nodiscard]] std::optional<int> exitCodeOfChild(std::string mode)
{
    auto path = std::string { CORE_CPP_EXIT_WITH_CLAIMS_CHILD };
    auto arguments = std::array<char*, 3> { path.data(), mode.data(), nullptr };
    // No environment: the child reads none, and `environ` is declared differently on every system.
    auto environment = std::array<char*, 1> { nullptr };
    auto child = pid_t {};
    if (::posix_spawn(&child, path.c_str(), nullptr, nullptr, arguments.data(), environment.data()) != 0)
        return std::nullopt;
    auto status = 0;
    if (::waitpid(child, &status, 0) != child || !WIFEXITED(status))
        return std::nullopt;
    return WEXITSTATUS(status);
}

/// A one-shot gate a thread parks at, in pthread_cond_wait, until another opens it.
class WorkerGate
{
  public:
    /// Lets every thread parked at the gate, and every later one, through.
    void open()
    {
        {
            auto const lock = std::scoped_lock { _mutex };
            _state = State::Open;
        }
        _opened.notify_all();
    }

    /// Parks the calling thread until open() was called.
    void waitUntilOpened()
    {
        auto lock = std::unique_lock { _mutex };
        _opened.wait(lock, [this] { return _state == State::Open; });
    }

  private:
    /// Whether open() was called.
    enum class State : std::uint8_t
    {
        Closed = 0,
        Open,
    };

    std::mutex _mutex;
    std::condition_variable _opened;
    State _state = State::Closed;
};

/// @return The handler @p signal is disposed to now.
[[nodiscard]] void (*currentHandler(int signal))(int)
{
    struct sigaction current {};
    ::sigaction(signal, nullptr, &current);
    return current.sa_handler;
}
} // namespace

TEST_CASE("TerminationRequests.raisedSignals", "[net][termination]")
{
    auto loop = Loop {};
    auto requests = core::net::makeTerminationRequests(loop.loop);
    REQUIRE(requests.has_value());

    SECTION("SIGINT raised while a wait is parked is an interrupt")
    {
        auto answer = std::optional<std::expected<TerminationRequest, NetError>> {};
        auto const finished = core::net::testing::blockOnWithin(
            loop.loop,
            core::net::testing::allOf(awaitInto(requests->get(), &answer), raiseLater(&loop.loop, SIGINT)),
            RequestDeadline);
        REQUIRE(finished);
        REQUIRE(answer.has_value());
        REQUIRE(answer->has_value());
        CHECK(**answer == TerminationRequest::Interrupt);
    }

    SECTION("SIGTERM is a termination")
    {
        REQUIRE(::raise(SIGTERM) == 0);
        CHECK(nextRequest(loop.loop, **requests) == TerminationRequest::Terminate);
    }

    SECTION("requests made while nothing waits are kept, oldest first")
    {
        REQUIRE(::raise(SIGTERM) == 0);
        REQUIRE(::raise(SIGINT) == 0);
        CHECK(nextRequest(loop.loop, **requests) == TerminationRequest::Terminate);
        CHECK(nextRequest(loop.loop, **requests) == TerminationRequest::Interrupt);
    }
}

TEST_CASE("TerminationRequests.threadCreatedBeforeTheFactory", "[net][termination][threading]")
{
    // The kernel delivers a process-directed signal to any thread that does not block it, and a
    // thread a program made before it asked for termination requests blocks nothing. Whatever
    // mechanism the factory chose must catch a signal arriving THERE: a signalfd with the mask set in
    // the calling thread alone leaves this thread on the default action, which ends the process.
    //
    // The worker parks in a condition variable, not a std::future: libstdc++'s future waits in a raw
    // futex, which ThreadSanitizer does not intercept, so TSan would hold the signal back until the
    // worker left that wait -- after the deadline. In pthread_cond_wait, TSan delivers it at once.
    auto gate = WorkerGate {};
    auto started = std::promise<pthread_t> {};
    auto worker = std::thread { [&started, &gate] {
        started.set_value(::pthread_self());
        gate.waitUntilOpened();
    } };
    auto const workerId = started.get_future().get();

    auto loop = Loop {};
    auto requests = core::net::makeTerminationRequests(loop.loop);
    if (!requests.has_value())
    {
        gate.open();
        worker.join();
    }
    REQUIRE(requests.has_value());

    auto const sent = ::pthread_kill(workerId, SIGINT);
    auto const request = nextRequest(loop.loop, **requests);
    gate.open();
    worker.join();
    REQUIRE(sent == 0);
    CHECK(request == TerminationRequest::Interrupt);
}

TEST_CASE("TerminationRequests.restoresDispositions", "[net][termination]")
{
    struct sigaction sentinel {};
    sentinel.sa_handler = &sentinelHandler;
    sigemptyset(&sentinel.sa_mask);
    struct sigaction interruptBefore {};
    struct sigaction terminateBefore {};
    REQUIRE(::sigaction(SIGINT, &sentinel, &interruptBefore) == 0);
    REQUIRE(::sigaction(SIGTERM, &sentinel, &terminateBefore) == 0);

    {
        auto loop = Loop {};
        auto requests = core::net::makeTerminationRequests(loop.loop);
        REQUIRE(requests.has_value());
        CHECK(currentHandler(SIGINT) != &sentinelHandler);
        CHECK(currentHandler(SIGTERM) != &sentinelHandler);
    }

    auto const interruptAfter = currentHandler(SIGINT);
    auto const terminateAfter = currentHandler(SIGTERM);
    ::sigaction(SIGINT, &interruptBefore, nullptr);
    ::sigaction(SIGTERM, &terminateBefore, nullptr);
    CHECK(interruptAfter == &sentinelHandler);
    CHECK(terminateAfter == &sentinelHandler);
}

TEST_CASE("TerminationRequests.destroyedWhileWaiting", "[net][termination]")
{
    // A wait parked when its object dies ends with OperationCancelled rather than touching it.
    auto loop = Loop {};
    auto requests = core::net::makeTerminationRequests(loop.loop);
    REQUIRE(requests.has_value());

    auto cancelled = false;
    auto parked = [](ITerminationRequests* source, bool* out) -> core::async::Task<void> {
        try
        {
            auto const answer = co_await source->waitForRequest();
            std::ignore = answer;
        }
        catch (core::async::OperationCancelled const&)
        {
            *out = true;
        }
    };
    auto destroyLater = [](EventLoop* on,
                           std::unique_ptr<ITerminationRequests>* owner) -> core::async::Task<void> {
        co_await on->delay(std::chrono::milliseconds { 10 });
        owner->reset();
    };
    auto const finished = core::net::testing::blockOnWithin(
        loop.loop,
        core::net::testing::allOf(parked(requests->get(), &cancelled), destroyLater(&loop.loop, &*requests)),
        RequestDeadline);
    CHECK(finished);
    CHECK(cancelled);
}

TEST_CASE("TerminationRequests.exitWhileHeld", "[net][termination]")
{
    // A process that returns from main still holding signals -- an `std::exit` with a live Shell,
    // whose ~Shell is what calls SignalHandler::restore() -- releases its claim during static
    // destruction, after the claim registry would have been destroyed were it an ordinary static.
    SECTION("a SignalHandler never restored")
    {
        CHECK(exitCodeOfChild("signal-handler") == 0);
    }

    SECTION("termination requests still alive")
    {
        CHECK(exitCodeOfChild("termination-requests") == 0);
    }
}
