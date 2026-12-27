// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// What `posix/UdpSocket.cpp` and `windows/UdpSocket.cpp` decide alike for an
/// @c IEndpointDatagramSocket: which calls are refused before the OS, and how a bounded receive waits.
/// Private to `core::net`.

#include <core/net/IEndpointDatagramSocket.hpp>
#include <core/net/IpSocketAddress.hpp>
#include <core/net/NetError.hpp>
#include <core/net/SocketAddress.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <utility>

namespace core::net::detail
{

/// Which IP versions a socket bound to an IPv6 address hears.
enum class Ipv6Reach : std::uint8_t
{
    PlatformDefault, ///< What the system is configured to: both on Linux, IPv6 alone on Windows.
    Ipv6Only,        ///< IPv6 alone, on every platform.
};

/// @param endpoint The endpoint a caller passed.
/// @return Nothing, or @c NetErrorCode::AddressError when it holds no IP address.
[[nodiscard]] inline std::expected<void, NetError> checkIpEndpoint(ResolvedEndpoint const& endpoint)
{
    if (!toIpSocketAddress(endpoint).has_value())
        return std::unexpected(
            makeNetError(NetErrorCode::AddressError, 0, "the endpoint holds no IP address"));
    return {};
}

/// Refuses a send that must not reach the OS.
/// @param isClosed Whether the socket is closed.
/// @param local What the socket is bound to.
/// @param to The destination.
/// @return Nothing, or @c NetErrorCode::BadHandle or @c NetErrorCode::AddressError.
[[nodiscard]] inline std::expected<void, NetError> checkEndpointSend(bool isClosed,
                                                                     ResolvedEndpoint const& local,
                                                                     ResolvedEndpoint const& to)
{
    if (isClosed)
        return std::unexpected(makeNetError(NetErrorCode::BadHandle, 0, "send on a closed socket"));
    if (to.length == 0 || to.family != local.family)
        return std::unexpected(
            makeNetError(NetErrorCode::AddressError, 0, "the endpoint is not of the socket's family"));
    return {};
}

/// Refuses a short send. It is not a partial write to retry: the rest, sent again, would be a second
/// message.
/// @param sent How much the stack placed.
/// @param size How much it was given.
/// @return Nothing, or @c NetErrorCode::MessageTooLarge.
[[nodiscard]] inline std::expected<void, NetError> checkWholeSend(std::size_t sent, std::size_t size)
{
    if (sent != size)
        return std::unexpected(
            makeNetError(NetErrorCode::MessageTooLarge, 0, "sendto placed part of the datagram"));
    return {};
}

/// Receives at once if it can, and waits only if it cannot and may.
///
/// Trying first keeps a receive that finds a datagram at one system call. The error of a receive that
/// finds none has no context, so that it allocates nothing: polling a socket that is mostly empty is
/// the ordinary case.
/// @param closed The socket's closed flag, which another thread may set meanwhile.
/// @param timeout How long to wait at most.
/// @param receiveNow Receives without waiting; @c NetErrorCode::WouldBlock when nothing is there.
/// @param waitReadable Waits for a number of milliseconds; answers whether something came.
/// @return The datagram, or why there is none; see @c IEndpointDatagramSocket::receive.
template <typename ReceiveNow, typename WaitReadable>
[[nodiscard]] std::expected<DatagramArrival, NetError> receiveWithin(std::atomic<bool> const& closed,
                                                                     std::chrono::milliseconds timeout,
                                                                     ReceiveNow const& receiveNow,
                                                                     WaitReadable const& waitReadable)
{
    if (closed.load(std::memory_order_acquire))
        return std::unexpected(makeNetError(NetErrorCode::BadHandle, 0, "receive on a closed socket"));

    auto const isNothingThere = [](std::expected<DatagramArrival, NetError> const& received) {
        return !received.has_value() && received.error().code == NetErrorCode::WouldBlock;
    };

    auto received = receiveNow();
    if (!isNothingThere(received) || timeout <= std::chrono::milliseconds::zero())
        return received;

    constexpr auto Longest = std::int64_t { std::numeric_limits<int>::max() };
    auto const arrived = waitReadable(static_cast<int>(std::min(std::int64_t { timeout.count() }, Longest)));
    if (closed.load(std::memory_order_acquire))
        return std::unexpected(makeNetError(NetErrorCode::Cancelled));
    if (!arrived.has_value())
        return std::unexpected(arrived.error());
    if (!*arrived)
        return std::unexpected(makeNetError(NetErrorCode::Timeout));

    // Readable is no promise: a datagram with a wrong checksum is dropped only when it is read.
    received = receiveNow();
    if (isNothingThere(received))
        return std::unexpected(makeNetError(NetErrorCode::Timeout));
    return received;
}

} // namespace core::net::detail
