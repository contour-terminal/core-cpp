// SPDX-License-Identifier: Apache-2.0
//
// A send and a receive of a datagram through resolved endpoints allocate nothing. A binary of its own,
// because it replaces the global allocation functions.
#include <core/net/IpSocketAddress.hpp>
#include <core/net/UdpSocket.hpp>
#include <core/net/testing/DatagramPayload.hpp>
#include <core/testing/ReplacedGlobalAllocation.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace
{

/// Every global `operator new` and `operator new[]` this process has served.
std::atomic<std::size_t> allocations { 0 };

} // namespace

void* core::testing::replacedAllocate(std::size_t size)
{
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (auto* const storage = std::malloc(size == 0 ? 1 : size))
        return storage;
    throw std::bad_alloc {};
}

void core::testing::replacedRelease(void* storage) noexcept
{
    std::free(storage);
}

TEST_CASE("A datagram sent and received through endpoints allocates nothing", "[net][datagram][endpoint]")
{
    using namespace std::chrono_literals;
    using core::net::IpSocketAddress;
    using core::net::Ipv4Address;

    auto const loopback =
        toEndpoint(IpSocketAddress { .address = Ipv4Address { .octets = { 127, 0, 0, 1 } } });
    auto const receiver = core::net::openEndpointUdpSocket(loopback);
    auto const sender = core::net::openEndpointUdpSocket(loopback);
    REQUIRE(receiver.has_value());
    REQUIRE(sender.has_value());
    auto const to = (*receiver)->localEndpoint();
    auto const payload = core::net::testing::datagramBytes("sixty times a second");
    auto buffer = std::array<std::byte, 1500> {};

    auto const before = allocations.load();
    auto const sent = (*sender)->send(payload, to);
    auto const arrival = (*receiver)->receive(buffer, 5s);
    auto const allocated = allocations.load() - before;

    REQUIRE(sent.has_value());
    REQUIRE(arrival.has_value());
    CHECK(arrival->size == payload.size());
    CHECK(allocated == 0);
}
