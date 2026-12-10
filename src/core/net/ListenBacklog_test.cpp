// SPDX-License-Identifier: Apache-2.0
#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/IAsyncAddressResolver.hpp>
#include <core/net/IConnector.hpp>
#include <core/net/IListener.hpp>
#include <core/net/ISocket.hpp>
#include <core/net/IoBackend.hpp>
#include <core/net/ListenBacklog.hpp>
#include <core/net/Sockets.hpp>
#include <core/net/testing/RawSockets.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <vector>

using core::async::Task;
using core::net::EventLoop;
using core::net::listenArgumentForDepth;
using core::net::ListenBacklog;
using core::net::ListenBacklogDialect;

namespace
{

constexpr auto IntMax = std::numeric_limits<int>::max();

// The mapping is pure and constexpr, so the rows are held at compile time as well as run time.
static_assert(listenArgumentForDepth(4096, ListenBacklogDialect::Posix) == 4096);
static_assert(listenArgumentForDepth(4096, ListenBacklogDialect::Windows) == -4096);
static_assert(ListenBacklog::depth(4096).argumentFor(ListenBacklogDialect::Windows) == -4096);

/// The burst core-cpp#74 measured: 300 connects to one loopback listener at once.
constexpr auto MeasuredBurst = std::uint32_t { 300 };

/// What a burst of dials left behind: the sockets that connected, kept open so their entries stay
/// in the queue, and the first dial that did not.
struct Burst
{
    std::vector<std::unique_ptr<core::net::ISocket>> connected; ///< Every dial that completed.
    std::optional<core::net::NetError> failure;                 ///< The first that did not.
};

/// Dials @p port @p count times and accepts nothing, so every completed dial is an entry in the
/// listener's accept queue. Each dial is bounded: one the queue has no room for retransmits its SYN
/// for a second or more, and a bound of half that ends the burst as a failure rather than a hang.
Task<void> dialBurst(EventLoop* loop, std::uint16_t port, std::uint32_t count, Burst* out)
{
    auto resolver = core::net::InlineAddressResolver {};
    for ([[maybe_unused]] auto const attempt: std::views::iota(std::uint32_t { 0 }, count))
    {
        auto dialled = co_await core::net::connect(
            loop,
            "127.0.0.1",
            port,
            &resolver,
            core::net::DialOptions { .connectTimeout = std::chrono::milliseconds { 500 } });
        if (!dialled.has_value())
        {
            out->failure = std::move(dialled.error());
            co_return;
        }
        out->connected.push_back(std::move(*dialled));
    }
}

/// Accepts @p count connections from @p listener, counting them into @p accepted.
Task<void> acceptAll(core::net::IListener* listener, std::uint32_t count, std::uint32_t* accepted)
{
    for ([[maybe_unused]] auto const attempt: std::views::iota(std::uint32_t { 0 }, count))
    {
        auto socket = co_await listener->accept();
        if (!socket.has_value())
            co_return;
        ++*accepted;
    }
}

} // namespace

TEST_CASE("ListenBacklog::depth is the plain value on POSIX and SOMAXCONN_HINT on Windows",
          "[net][listen-backlog]")
{
    for (auto const depth:
         { std::uint32_t { 1 }, std::uint32_t { 128 }, std::uint32_t { 300 }, std::uint32_t { 4096 } })
    {
        INFO("depth " << depth);
        auto const backlog = ListenBacklog::depth(depth);
        CHECK(backlog.argumentFor(ListenBacklogDialect::Posix) == static_cast<int>(depth));
        // SOMAXCONN_HINT(b) is -(b): the spelling fastcached wrote by hand as -4096.
        CHECK(backlog.argumentFor(ListenBacklogDialect::Windows) == -static_cast<int>(depth));
    }
}

TEST_CASE("ListenBacklog::depth is bounded into each dialect's argument", "[net][listen-backlog]")
{
    // A queue asked to be empty is a mistake, not a request; it asks for one connection.
    CHECK(listenArgumentForDepth(0, ListenBacklogDialect::Posix) == 1);
    CHECK(listenArgumentForDepth(0, ListenBacklogDialect::Windows) == -1);

    // The hint's own ceiling on Windows, which Windows would lower a deeper one to anyway.
    CHECK(listenArgumentForDepth(65535, ListenBacklogDialect::Windows) == -65535);
    CHECK(listenArgumentForDepth(65536, ListenBacklogDialect::Windows) == -65535);
    CHECK(listenArgumentForDepth(std::numeric_limits<std::uint32_t>::max(), ListenBacklogDialect::Windows)
          == -65535);

    // POSIX passes anything an int holds; the kernel lowers it to somaxconn.
    CHECK(listenArgumentForDepth(65536, ListenBacklogDialect::Posix) == 65536);
    CHECK(listenArgumentForDepth(static_cast<std::uint32_t>(IntMax), ListenBacklogDialect::Posix) == IntMax);
    CHECK(listenArgumentForDepth(std::numeric_limits<std::uint32_t>::max(), ListenBacklogDialect::Posix)
          == IntMax);
}

TEST_CASE("A ListenBacklog made from an int is passed as it is on every platform", "[net][listen-backlog]")
{
    for (auto const dialect: { ListenBacklogDialect::Posix, ListenBacklogDialect::Windows })
    {
        // fastcached's hand-spelled SOMAXCONN_HINT(4096) keeps working, unchanged.
        CHECK(ListenBacklog { -4096 }.argumentFor(dialect) == -4096);
        CHECK(ListenBacklog::verbatim(128).argumentFor(dialect) == 128);
        CHECK(ListenBacklog { 0 }.argumentFor(dialect) == 0);
    }
    // The default is what every release before this one passed: 128, as it is.
    CHECK(core::net::ListenOptions {}.backlog == ListenBacklog::verbatim(128));
    CHECK(core::net::ListenOptions { .backlog = 1 }.backlog == ListenBacklog::verbatim(1));
    CHECK(ListenBacklog::verbatim(4096) != ListenBacklog::depth(4096));
}

TEST_CASE("ListenBacklogSpellings has a row for every dialect, in enumerator order", "[net][listen-backlog]")
{
    auto const& rows = core::net::ListenBacklogSpellings;
    for (auto const index: std::views::iota(std::size_t { 0 }, rows.size()))
    {
        CHECK(static_cast<std::size_t>(rows.at(index).dialect) == index);
        CHECK(rows.at(index).fewest >= 1);
        CHECK(rows.at(index).most <= static_cast<std::uint32_t>(IntMax));
    }
}

TEST_CASE("A listener asked for a deep queue holds a burst nobody accepts", "[net][listen-backlog][loopback]")
{
    auto const ceiling = core::net::testing::listenQueueCeiling();
    if (!ceiling.has_value())
        SKIP("this platform does not say how deep the kernel lets a listen queue be, so a burst "
             "that overflows could be the machine's configuration rather than the request");
    // Sized by the kernel's ceiling, which no request goes past: macOS ships kern.ipc.somaxconn at
    // 128, Linux net.core.somaxconn at 4096, and Windows has none below the hint's 65535.
    auto const burst = std::min(MeasuredBurst, *ceiling);
    INFO("kernel ceiling " << *ceiling << ", burst " << burst);

    auto backend = core::net::makeDefaultBackend();
    auto loop = EventLoop { *backend };
    auto bound = core::net::listen(
        loop,
        core::net::ListenOptions { .host = "127.0.0.1", .backlog = ListenBacklog::depth(MeasuredBurst) });
    REQUIRE(bound.has_value());
    auto listener = std::move(*bound);

    auto dialled = Burst {};
    loop.blockOn(dialBurst(&loop, listener->boundPort(), burst, &dialled));
    if (dialled.failure.has_value())
        FAIL("dial " << dialled.connected.size() + 1 << " of " << burst
                     << " found no room in the queue: " << dialled.failure->toString());
    CHECK(dialled.connected.size() == burst);

    // Every one of them is a connection the listener then hands out.
    auto accepted = std::uint32_t { 0 };
    loop.blockOn(acceptAll(listener.get(), burst, &accepted));
    CHECK(accepted == burst);
}
