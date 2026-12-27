// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// `IEndpointDatagramSocket` -- a UDP socket for a program with a loop of its own that sends and
/// receives many datagrams a second and must never wait for one it did not ask to wait for.
///
/// @c IDatagramSocket (`<core/net/IDatagramSocket.hpp>`) takes a host as text, looks it up on every
/// send and hands each datagram back in a vector of its own, which suits a few datagrams a minute.
/// This one takes a @c ResolvedEndpoint and the caller's buffer: a send and a receive that succeed
/// look nothing up and allocate nothing. @c IAsyncDatagramSocket is the third, for a flow on an
/// @c EventLoop.
///
/// The implementation is the socket behind @c openEndpointUdpSocket (`<core/net/UdpSocket.hpp>`).
/// Nothing here throws: this header and what implements it build without exceptions and RTTI.

#include <core/net/NetError.hpp>
#include <core/net/SocketAddress.hpp>

#include <chrono>
#include <cstddef>
#include <expected>
#include <span>

namespace core::net
{

/// A datagram that was received into the caller's buffer.
struct DatagramArrival
{
    std::size_t size { 0 }; ///< How many bytes of the buffer it fills; zero for an empty datagram.

    /// The sender, as the kernel reports it, ready to be answered with @c IEndpointDatagramSocket::send.
    /// @c toIpSocketAddress makes a value of it that can be compared.
    ResolvedEndpoint from;
};

/// A bound UDP socket that sends to, and receives from, resolved endpoints.
///
/// **Refusals that never reach the OS** have systemCode 0: a call after @c close is
/// @c NetErrorCode::BadHandle, and an endpoint that is empty or of the other address family is
/// @c NetErrorCode::AddressError.
///
/// **Threads.** One thread may receive while others send, and any thread may call @c close. The
/// destructor needs every call to have returned.
class IEndpointDatagramSocket
{
  public:
    IEndpointDatagramSocket() = default;
    IEndpointDatagramSocket(IEndpointDatagramSocket const&) = delete;
    IEndpointDatagramSocket(IEndpointDatagramSocket&&) = delete;
    IEndpointDatagramSocket& operator=(IEndpointDatagramSocket const&) = delete;
    IEndpointDatagramSocket& operator=(IEndpointDatagramSocket&&) = delete;
    virtual ~IEndpointDatagramSocket() = default;

    /// Sends one datagram, without waiting.
    ///
    /// Success means that the local stack accepted the whole message, not that it arrived.
    /// @param payload The whole message.
    /// @param to The destination.
    /// @return Nothing, or why the local stack refused it: @c NetErrorCode::WouldBlock when the send
    ///         buffer is full, @c NetErrorCode::MessageTooLarge when no datagram can be that long.
    [[nodiscard]] virtual std::expected<void, NetError> send(std::span<std::byte const> payload,
                                                             ResolvedEndpoint const& to) = 0;

    /// Receives one datagram into @p buffer.
    ///
    /// **Whole or not at all.** A datagram longer than @p buffer is dropped and answered
    /// @c NetErrorCode::MessageTooLarge; what @p buffer then holds is unspecified, and the next
    /// receive answers the next datagram. @c MaxIpv6DatagramPayload bytes hold any datagram.
    /// @param buffer Where the payload goes.
    /// @param timeout How long to wait at most. Zero or less does not wait at all.
    /// @return The datagram, or @c NetErrorCode::WouldBlock when nothing was there and @p timeout
    ///         asked for no wait, @c NetErrorCode::Timeout when nothing came in time (a signal may end
    ///         the wait early), @c NetErrorCode::Cancelled when @c close was called meanwhile, or what
    ///         the OS reported. @c isDeadlineExpiry is true for the first two.
    [[nodiscard]] virtual std::expected<DatagramArrival, NetError> receive(
        std::span<std::byte> buffer, std::chrono::milliseconds timeout) = 0;

    /// @return The bound address and port, as the kernel reports them.
    [[nodiscard]] virtual ResolvedEndpoint localEndpoint() const = 0;

    /// Stops the socket. A receive that is waiting on another thread is not woken: it answers
    /// @c NetErrorCode::Cancelled when its wait ends. The port is released by the destructor.
    virtual void close() noexcept = 0;
};

} // namespace core::net
