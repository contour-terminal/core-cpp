// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// The three OS calls an @c ITcpSocket makes that differ by platform in more than a constant:
/// creating the socket, `bind` and `listen`; and the one constant every listener needs, how the
/// platform's `listen` reads its backlog. Defined in `posix/PosixTcpSocket.cpp` and
/// `windows/IocpTcpSocket.cpp`; the socket's lifecycle itself is written once, in `TcpSocket.cpp`.

#include <core/net/IpSocketAddress.hpp>
#include <core/net/ListenBacklog.hpp>
#include <core/net/NetError.hpp>
#include <core/net/SocketAddress.hpp>
#include <core/net/detail/DialPrimitives.hpp>
#include <core/platform/Types.hpp>

#include <expected>

namespace core::net::detail
{

/// Creates an unbound TCP socket of @p family, of the kind the platform's dial takes: non-blocking
/// and close-on-exec on POSIX (what @c openDialSocket makes), overlapped and not inheritable on
/// Windows (what `ConnectEx` and `AcceptEx` need). An IPv6 socket is made IPv6-only.
/// @param family The address family.
/// @return The handles -- on Windows with no readiness event, which a completion-port socket does
///         not use -- or the classified OS error.
[[nodiscard]] std::expected<DialHandles, NetError> openTcpHandles(AddressFamily family);

/// `bind`, and nothing else: the reuse-address options are the caller's, from
/// @c reuseAddressOptions.
/// @param socket The socket.
/// @param local The address and port.
/// @return Nothing, or the classified OS error (@c NetErrorCode::AddressInUse for a port in use).
[[nodiscard]] std::expected<void, NetError> bindTcpHandle(platform::NativeHandle socket,
                                                          ResolvedEndpoint const& local);

/// @return How this platform's `listen` reads its backlog: @c ListenBacklogDialect::Posix or
///         @c ListenBacklogDialect::Windows, chosen by which of the two files is built rather than
///         by an `#ifdef`. What `listen()`, `ITcpSocket::listen` and nothing else spell a depth for.
[[nodiscard]] ListenBacklogDialect nativeListenBacklogDialect() noexcept;

/// `listen`.
/// @param socket A bound socket.
/// @param backlog The argument, already spelled for the platform.
/// @return Nothing, or the classified OS error.
[[nodiscard]] std::expected<void, NetError> listenTcpHandle(platform::NativeHandle socket, int backlog);

} // namespace core::net::detail
