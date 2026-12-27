// SPDX-License-Identifier: Apache-2.0
#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/IAsyncAddressResolver.hpp>
#include <core/net/IConnector.hpp>
#include <core/net/IListener.hpp>
#include <core/net/ISocket.hpp>
#include <core/net/ITcpSocket.hpp>
#include <core/net/IoBackend.hpp>
#include <core/net/IpSocketAddress.hpp>
#include <core/net/ListenBacklog.hpp>
#include <core/net/Sockets.hpp>
#include <core/net/testing/RawSockets.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

using core::async::Task;
using core::net::EventLoop;
using core::net::listenArgumentForDepth;
using core::net::listenArgumentOf;
using core::net::ListenBacklogDialect;
using core::net::ListenOptions;

namespace
{

constexpr auto IntMax = std::numeric_limits<int>::max();
constexpr auto IntMin = std::numeric_limits<int>::min();

// The mapping is pure and constexpr, so the rows are held at compile time as well as run time.
static_assert(listenArgumentForDepth(4096, ListenBacklogDialect::Posix) == 4096);
static_assert(listenArgumentForDepth(4096, ListenBacklogDialect::Windows) == -4096);
static_assert(listenArgumentOf(ListenOptions { .queueDepth = 4096 }, ListenBacklogDialect::Windows) == -4096);

/// The burst core-cpp#74 measured: 300 connects to one loopback listener at once.
constexpr auto MeasuredBurst = 300;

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
Task<void> dialBurst(EventLoop* loop, std::uint16_t port, int count, Burst* out)
{
    auto resolver = core::net::InlineAddressResolver {};
    for ([[maybe_unused]] auto const attempt: std::views::iota(0, count))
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
Task<void> acceptAll(core::net::IListener* listener, int count, int* accepted)
{
    for ([[maybe_unused]] auto const attempt: std::views::iota(0, count))
    {
        auto socket = co_await listener->accept();
        if (!socket.has_value())
            co_return;
        ++*accepted;
    }
}

} // namespace

TEST_CASE("listenArgumentForDepth is the plain value on POSIX and SOMAXCONN_HINT on Windows",
          "[net][listen-backlog]")
{
    for (auto const depth: { 200, 300, 4096, 65535 })
    {
        INFO("depth " << depth);
        CHECK(listenArgumentForDepth(depth, ListenBacklogDialect::Posix) == depth);
        // SOMAXCONN_HINT(b) is -(b): the spelling fastcached wrote by hand as -4096.
        CHECK(listenArgumentForDepth(depth, ListenBacklogDialect::Windows) == -depth);
    }
}

TEST_CASE("listenArgumentForDepth bounds a depth to what each platform gives", "[net][listen-backlog]")
{
    // Zero or less asks for the platform's lowest: one on POSIX, 200 on Windows, which raises any
    // smaller hint to it.
    for (auto const depth: { IntMin, -4096, -1, 0 })
    {
        INFO("depth " << depth);
        CHECK(listenArgumentForDepth(depth, ListenBacklogDialect::Posix) == 1);
        CHECK(listenArgumentForDepth(depth, ListenBacklogDialect::Windows) == -200);
    }
    CHECK(listenArgumentForDepth(1, ListenBacklogDialect::Posix) == 1);
    CHECK(listenArgumentForDepth(1, ListenBacklogDialect::Windows) == -200);
    CHECK(listenArgumentForDepth(199, ListenBacklogDialect::Windows) == -200);

    // The hint's own ceiling on Windows; POSIX passes anything an int holds, which the kernel
    // lowers to somaxconn.
    CHECK(listenArgumentForDepth(65536, ListenBacklogDialect::Windows) == -65535);
    CHECK(listenArgumentForDepth(IntMax, ListenBacklogDialect::Windows) == -65535);
    CHECK(listenArgumentForDepth(65536, ListenBacklogDialect::Posix) == 65536);
    CHECK(listenArgumentForDepth(IntMax, ListenBacklogDialect::Posix) == IntMax);
}

TEST_CASE("ListenOptions passes the backlog as it is unless it is the default or a queue depth is set",
          "[net][listen-backlog]")
{
    for (auto const dialect: { ListenBacklogDialect::Posix, ListenBacklogDialect::Windows })
    {
        // Unset, a backlog left at its default is that depth, spelled for the platform (core-cpp#139):
        // the plain 128 on POSIX as ever, Windows' lowest hint, SOMAXCONN_HINT(200), there.
        CHECK(listenArgumentOf(ListenOptions {}, dialect)
              == listenArgumentForDepth(core::net::DefaultListenBacklog, dialect));
        // Any other backlog reaches `::listen` exactly as before: a backlog of 1, and fastcached's
        // hand-spelled SOMAXCONN_HINT(4096).
        CHECK(listenArgumentOf(ListenOptions { .backlog = 1 }, dialect) == 1);
        // Only the default itself: its neighbours pass as they are.
        CHECK(listenArgumentOf(ListenOptions { .backlog = core::net::DefaultListenBacklog - 1 }, dialect)
              == 127);
        CHECK(listenArgumentOf(ListenOptions { .backlog = core::net::DefaultListenBacklog + 1 }, dialect)
              == 129);
        CHECK(listenArgumentOf(ListenOptions { .backlog = -4096 }, dialect) == -4096);

        // Set, it decides, and the backlog is ignored.
        CHECK(listenArgumentOf(ListenOptions { .backlog = 1, .queueDepth = 4096 }, dialect)
              == listenArgumentForDepth(4096, dialect));
    }
    CHECK_FALSE(ListenOptions {}.queueDepth.has_value());
    // So Windows gets a deeper queue by default than the plain 128 it overflowed -- its lowest hint,
    // SOMAXCONN_HINT(200) -- and POSIX the same one.
    CHECK(listenArgumentOf(ListenOptions {}, ListenBacklogDialect::Windows) == -200);
    CHECK(listenArgumentOf(ListenOptions {}, ListenBacklogDialect::Posix) == 128);
    // A backlog set to the default cannot be told from one left at it: the depth too, deeper, never
    // shallower.
    CHECK(listenArgumentOf(ListenOptions { .backlog = core::net::DefaultListenBacklog },
                           ListenBacklogDialect::Windows)
          == -200);
}

TEST_CASE("The depth a listener asks for is the limit the kernel records", "[net][listen-backlog][loopback]")
{
    // Deterministic where the kernel can be asked (Linux, through TCP_INFO): no burst, no timing.
    auto const ceiling = core::net::testing::listenQueueCeiling();
    auto backend = core::net::makeDefaultBackend().value();
    auto loop = EventLoop { *backend };
    auto bound = core::net::listen(loop, ListenOptions { .host = "127.0.0.1", .queueDepth = MeasuredBurst });
    REQUIRE(bound.has_value());
    auto const limit = core::net::testing::listenQueueLimit(**bound);
    if (!limit.has_value() || !ceiling.has_value())
        SKIP("this platform cannot report a listening socket's queue limit");
    INFO("kernel ceiling " << *ceiling);
    CHECK(*limit == std::min(MeasuredBurst, *ceiling));

    SECTION("ITcpSocket::listen spells its depth through the same rows")
    {
        auto socket = core::net::openTcpSocket(loop, core::net::AddressFamily::Ipv4);
        REQUIRE(socket.has_value());
        auto listener = (*socket)->listen(MeasuredBurst);
        REQUIRE(listener.has_value());
        CHECK(core::net::testing::listenQueueLimit(**listener) == std::min(MeasuredBurst, *ceiling));
    }
}

TEST_CASE("A listener asked for a deep queue holds a burst nobody accepts", "[net][listen-backlog][loopback]")
{
    auto const ceiling = core::net::testing::listenQueueCeiling();
    if (!ceiling.has_value())
        SKIP("this platform does not say how deep the kernel lets a listen queue be, so a burst "
             "that overflows could be the machine's configuration rather than the request");
    // At or below the default, a listener that asked for depth and one that asked for nothing get
    // the same queue, and the case could not tell them apart. Stock macOS (kern.ipc.somaxconn 128)
    // is such a machine; Linux (4096) and Windows (no ceiling below the hint's 65535) are not.
    if (*ceiling <= ListenOptions {}.backlog)
        SKIP("the kernel lowers every listen queue to "
             << *ceiling << ", which cannot tell a deep queue from the default");
    auto const burst = std::min(MeasuredBurst, *ceiling);
    INFO("kernel ceiling " << *ceiling << ", burst " << burst);

    auto backend = core::net::makeDefaultBackend().value();
    auto loop = EventLoop { *backend };
    // Twice the burst, so no platform's own rounding of the queue puts the burst at its edge.
    auto bound = core::net::listen(loop, ListenOptions { .host = "127.0.0.1", .queueDepth = 2 * burst });
    REQUIRE(bound.has_value());
    auto listener = std::move(*bound);

    auto dialled = Burst {};
    loop.blockOn(dialBurst(&loop, listener->boundPort(), burst, &dialled));
    if (dialled.failure.has_value())
        FAIL("dial " << dialled.connected.size() + 1 << " of " << burst
                     << " found no room in the queue: " << dialled.failure->toString());
    CHECK(std::cmp_equal(dialled.connected.size(), burst));

    // Every one of them is a connection the listener then hands out.
    auto accepted = 0;
    loop.blockOn(acceptAll(listener.get(), burst, &accepted));
    CHECK(accepted == burst);
}
