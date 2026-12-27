// SPDX-License-Identifier: Apache-2.0
#include <core/net/IEndpointDatagramSocket.hpp>
#include <core/net/IpSocketAddress.hpp>
#include <core/net/UdpSocket.hpp>
#include <core/net/testing/DatagramPayload.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using core::net::BroadcastMode;
using core::net::IEndpointDatagramSocket;
using core::net::IpSocketAddress;
using core::net::Ipv4Address;
using core::net::Ipv6Address;
using core::net::isDeadlineExpiry;
using core::net::NetErrorCode;
using core::net::openEndpointUdpSocket;
using core::net::PortSharing;
using core::net::ResolvedEndpoint;
using core::net::toEndpoint;
using core::net::toIpSocketAddress;
using core::net::testing::datagramBytes;

// Real sockets on loopback, on ports the kernel chooses, so that the cases can run beside each other.

namespace
{

/// @param port The port, in host byte order.
/// @return 127.0.0.1 with @p port.
[[nodiscard]] ResolvedEndpoint ipv4Loopback(std::uint16_t port = 0)
{
    return toEndpoint(
        IpSocketAddress { .address = Ipv4Address { .octets = { 127, 0, 0, 1 } }, .port = port });
}

/// @param port The port, in host byte order.
/// @return ::1 with @p port.
[[nodiscard]] ResolvedEndpoint ipv6Loopback(std::uint16_t port = 0)
{
    return toEndpoint(
        IpSocketAddress { .address = Ipv6Address { .segments = { 0, 0, 0, 0, 0, 0, 0, 1 } }, .port = port });
}

/// @param endpoint An endpoint of a socket here.
/// @return Its typed form, which can be compared; port 0 of 0.0.0.0 when it is no IP address.
[[nodiscard]] IpSocketAddress addressOf(ResolvedEndpoint const& endpoint)
{
    return toIpSocketAddress(endpoint).value_or(IpSocketAddress {});
}

/// @return A socket on the IPv4 loopback, or null after a failed check.
[[nodiscard]] std::unique_ptr<IEndpointDatagramSocket> openLoopback()
{
    auto socket = openEndpointUdpSocket(ipv4Loopback());
    if (!socket.has_value())
        FAIL("cannot open a loopback socket: " << socket.error().toString());
    return std::move(*socket);
}

/// @param buffer The buffer a datagram was received into.
/// @param size How much of it the datagram fills.
/// @return Those bytes as text.
[[nodiscard]] std::string textOf(std::span<std::byte const> buffer, std::size_t size)
{
    return { reinterpret_cast<char const*>(buffer.data()), size };
}

} // namespace

TEST_CASE("An endpoint socket receives into the caller's buffer and answers the sender",
          "[net][datagram][endpoint]")
{
    auto const server = openLoopback();
    auto const client = openLoopback();
    auto buffer = std::array<std::byte, 64> {};

    REQUIRE(client->send(datagramBytes("question"), server->localEndpoint()).has_value());
    auto const question = server->receive(buffer, 5s);
    REQUIRE(question.has_value());
    CHECK(textOf(buffer, question->size) == "question");
    CHECK(addressOf(question->from) == addressOf(client->localEndpoint()));

    REQUIRE(server->send(datagramBytes("answer"), question->from).has_value());
    auto const answer = client->receive(buffer, 5s);
    REQUIRE(answer.has_value());
    CHECK(textOf(buffer, answer->size) == "answer");
}

TEST_CASE("An endpoint socket reports the port the kernel chose", "[net][datagram][endpoint]")
{
    auto const socket = openLoopback();
    auto const bound = toIpSocketAddress(socket->localEndpoint());
    REQUIRE(bound.has_value());
    CHECK(bound->port != 0);
}

TEST_CASE("A receive with timeout zero does not wait", "[net][datagram][endpoint]")
{
    auto const socket = openLoopback();
    auto buffer = std::array<std::byte, 64> {};

    auto const timeout = GENERATE(0ms, -1ms);
    auto const nothing = socket->receive(buffer, timeout);
    REQUIRE_FALSE(nothing.has_value());
    CHECK(nothing.error().code == NetErrorCode::WouldBlock);

    // A wait of the shortest timeout the OS knows, one millisecond, would take these two seconds.
    auto const start = std::chrono::steady_clock::now();
    auto expired = 0;
    for ([[maybe_unused]] auto const round: std::views::iota(0, 2000))
        if (auto const again = socket->receive(buffer, timeout); !again.has_value())
            ++expired;
    CHECK(expired == 2000);
    CHECK(std::chrono::steady_clock::now() - start < 2s);
}

TEST_CASE("A receive with timeout zero returns a datagram that is there", "[net][datagram][endpoint]")
{
    auto const receiver = openLoopback();
    auto const sender = openLoopback();
    auto buffer = std::array<std::byte, 64> {};
    REQUIRE(sender->send(datagramBytes("one"), receiver->localEndpoint()).has_value());
    REQUIRE(sender->send(datagramBytes("two"), receiver->localEndpoint()).has_value());

    // The first is waited for, because a stack may deliver late. macOS and Windows deliver over
    // loopback on a thread of their own, so the second is polled for, with a bound.
    REQUIRE(receiver->receive(buffer, 5s).has_value());
    auto second = receiver->receive(buffer, 0ms);
    for ([[maybe_unused]] auto const round: std::views::iota(0, 500))
    {
        if (second.has_value())
            break;
        std::this_thread::sleep_for(10ms);
        second = receiver->receive(buffer, 0ms);
    }
    INFO("polled 5s for the second datagram");
    REQUIRE(second.has_value());
    CHECK(textOf(buffer, second->size) == "two");
}

TEST_CASE("A bounded receive that gets nothing is a Timeout", "[net][datagram][endpoint]")
{
    auto const socket = openLoopback();
    auto buffer = std::array<std::byte, 64> {};
    auto const nothing = socket->receive(buffer, 20ms);
    REQUIRE_FALSE(nothing.has_value());
    CHECK(nothing.error().code == NetErrorCode::Timeout);
    CHECK(isDeadlineExpiry(nothing.error().code));
}

TEST_CASE("A datagram longer than the caller's buffer is dropped whole", "[net][datagram][endpoint]")
{
    auto const receiver = openLoopback();
    auto const sender = openLoopback();
    auto buffer = std::array<std::byte, 16> {};
    REQUIRE(sender->send(datagramBytes(std::string(17, 'L')), receiver->localEndpoint()).has_value());
    REQUIRE(sender->send(datagramBytes(std::string(16, 'f')), receiver->localEndpoint()).has_value());

    auto const tooLong = receiver->receive(buffer, 5s);
    REQUIRE_FALSE(tooLong.has_value());
    CHECK(tooLong.error().code == NetErrorCode::MessageTooLarge);

    // One that fills the buffer exactly is not cut.
    auto const full = receiver->receive(buffer, 5s);
    REQUIRE(full.has_value());
    CHECK(textOf(buffer, full->size) == std::string(16, 'f'));
}

TEST_CASE("An empty datagram is a datagram", "[net][datagram][endpoint]")
{
    auto const receiver = openLoopback();
    auto const sender = openLoopback();
    auto buffer = std::array<std::byte, 16> {};
    REQUIRE(sender->send({}, receiver->localEndpoint()).has_value());
    auto const empty = receiver->receive(buffer, 5s);
    REQUIRE(empty.has_value());
    CHECK(empty->size == 0);
}

TEST_CASE("A send that no datagram can carry is MessageTooLarge", "[net][datagram][endpoint]")
{
    auto const sender = openLoopback();
    auto const oversized = std::vector<std::byte>(70000);
    auto const refused = sender->send(oversized, sender->localEndpoint());
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().code == NetErrorCode::MessageTooLarge);
}

TEST_CASE("An endpoint of no or of the other family is refused before the OS", "[net][datagram][endpoint]")
{
    auto const socket = openLoopback();
    auto const nowhere = GENERATE(ResolvedEndpoint {}, ipv6Loopback(7000));

    auto const sent = socket->send(datagramBytes("x"), nowhere);
    REQUIRE_FALSE(sent.has_value());
    CHECK(sent.error().code == NetErrorCode::AddressError);
    CHECK(sent.error().systemCode == 0);

    auto const unbound = openEndpointUdpSocket(ResolvedEndpoint {});
    REQUIRE_FALSE(unbound.has_value());
    CHECK(unbound.error().code == NetErrorCode::AddressError);
}

TEST_CASE("A peer that is gone does not fail the next receive", "[net][datagram][endpoint]")
{
    // Winsock reports the ICMP port-unreachable of an earlier send as a failure of the next receive,
    // unless the socket is told not to: a server would lose a receive to every client that left.
    auto const server = openLoopback();
    auto const client = openLoopback();
    auto const gone = openLoopback()->localEndpoint();
    auto buffer = std::array<std::byte, 64> {};

    REQUIRE(server->send(datagramBytes("anybody?"), gone).has_value());
    REQUIRE(client->send(datagramBytes("still here"), server->localEndpoint()).has_value());
    auto const arrival = server->receive(buffer, 5s);
    REQUIRE(arrival.has_value());
    CHECK(textOf(buffer, arrival->size) == "still here");
}

TEST_CASE("Endpoint sockets speak IPv6", "[net][datagram][endpoint]")
{
    auto const receiver = openEndpointUdpSocket(ipv6Loopback());
    if (!receiver.has_value())
        SKIP("this host has no IPv6 loopback: " << receiver.error().toString());
    auto const sender = openEndpointUdpSocket(ipv6Loopback());
    REQUIRE(sender.has_value());
    auto buffer = std::array<std::byte, 64> {};

    REQUIRE((*sender)->send(datagramBytes("six"), (*receiver)->localEndpoint()).has_value());
    auto const arrival = (*receiver)->receive(buffer, 5s);
    REQUIRE(arrival.has_value());
    CHECK(textOf(buffer, arrival->size) == "six");
    CHECK(addressOf(arrival->from) == addressOf((*sender)->localEndpoint()));
}

TEST_CASE("An exclusive endpoint socket keeps its address, a shared one does not",
          "[net][datagram][endpoint]")
{
    auto const held = openLoopback();
    auto const refused = openEndpointUdpSocket(held->localEndpoint());
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().code == NetErrorCode::AddressInUse);

    auto const first = openEndpointUdpSocket(ipv4Loopback(), BroadcastMode::Off, PortSharing::Shared);
    REQUIRE(first.has_value());
    CHECK(openEndpointUdpSocket((*first)->localEndpoint(), BroadcastMode::Off, PortSharing::Shared)
              .has_value());
}

TEST_CASE("A closed endpoint socket refuses every call", "[net][datagram][endpoint]")
{
    auto const socket = openLoopback();
    auto buffer = std::array<std::byte, 64> {};
    socket->close();

    auto const received = socket->receive(buffer, 5s);
    REQUIRE_FALSE(received.has_value());
    CHECK(received.error().code == NetErrorCode::BadHandle);
    auto const sent = socket->send(datagramBytes("x"), socket->localEndpoint());
    REQUIRE_FALSE(sent.has_value());
    CHECK(sent.error().code == NetErrorCode::BadHandle);
}

TEST_CASE("A close on another thread ends a receive loop", "[net][datagram][endpoint]")
{
    auto const socket = openLoopback();
    auto buffer = std::array<std::byte, 64> {};
    auto closer = std::thread { [&socket] {
        std::this_thread::sleep_for(50ms);
        socket->close();
    } };

    auto last = NetErrorCode::Timeout;
    for ([[maybe_unused]] auto const round: std::views::iota(0, 500))
    {
        auto const received = socket->receive(buffer, 20ms);
        last = received.has_value() ? NetErrorCode::Ok : received.error().code;
        if (last != NetErrorCode::Timeout)
            break;
    }
    closer.join();
    INFO("received for up to 10s, 20ms at a time, until the close was seen");
    // Cancelled when it came during a wait, BadHandle when it came between two.
    CHECK((last == NetErrorCode::Cancelled || last == NetErrorCode::BadHandle));
}
