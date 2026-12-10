// SPDX-License-Identifier: Apache-2.0
#include <core/net/testing/RawSockets.hpp>

#include <core/net/posix/PosixListener.hpp>
#include <core/net/posix/PosixSocket.hpp>

// <sys/types.h> comes before <sys/sysctl.h> below, as FreeBSD's sysctl(3) asks.
#include <sys/socket.h>
#include <sys/types.h>

#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>

// One variant per kernel within the POSIX family, for the two questions below that only some
// kernels answer: the somaxconn ceiling (sysctl on Apple and FreeBSD, /proc on Linux) and a
// listener's queue limit (TCP_INFO, Linux only).
#if defined(__APPLE__) || defined(__FreeBSD__)
    #include <sys/sysctl.h>
#endif
#ifdef __linux__
    #include <fstream>

    #include <netinet/tcp.h>
#endif

namespace core::net::testing
{

void closeRawSocket(platform::NativeHandle handle) noexcept
{
    if (handle != platform::InvalidHandle)
        ::close(handle);
}

platform::NativeHandle openRawTcpSocket() noexcept
{
    return ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
}

RawConnection rawLoopbackConnection() noexcept
{
    auto const listener = RawSocket { openRawTcpSocket() };
    if (listener.get() == platform::InvalidHandle)
        return {};
    auto address = sockaddr_in {};
    address.sin_family = AF_INET;
    address.sin_port = 0;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    auto* const generic = reinterpret_cast<sockaddr*>(&address);
    auto length = static_cast<socklen_t>(sizeof(address));
    if (::bind(listener.get(), generic, length) != 0 || ::listen(listener.get(), 1) != 0
        || ::getsockname(listener.get(), generic, &length) != 0)
        return {};

    auto client = RawSocket { openRawTcpSocket() };
    if (client.get() == platform::InvalidHandle
        || ::connect(client.get(), generic, static_cast<socklen_t>(sizeof(address))) != 0)
        return {};
    auto accepted = RawSocket { ::accept(listener.get(), nullptr, nullptr) };
    if (accepted.get() == platform::InvalidHandle)
        return {};
    return RawConnection { .client = client.release(), .accepted = accepted.release() };
}

bool rawSendAll(platform::NativeHandle handle, std::string_view payload) noexcept
{
    auto const sent = ::send(handle, payload.data(), payload.size(), 0);
    return sent >= 0 && static_cast<std::size_t>(sent) == payload.size();
}

std::ptrdiff_t rawReceive(platform::NativeHandle handle, std::span<char> into) noexcept
{
    return ::recv(handle, into.data(), into.size(), 0);
}

platform::NativeHandle nativeHandleOf(ISocket const& socket) noexcept
{
    if (auto const* posix = dynamic_cast<PosixSocket const*>(&socket))
        return posix->native();
    return platform::InvalidHandle;
}

platform::NativeHandle nativeHandleOf(IListener const& listener) noexcept
{
    if (auto const* posix = dynamic_cast<PosixListener const*>(&listener))
        return posix->native();
    return platform::InvalidHandle;
}

std::optional<int> listenQueueCeiling()
{
#if defined(__APPLE__) || defined(__FreeBSD__)
    auto ceiling = 0;
    auto size = sizeof(ceiling);
    if (::sysctlbyname("kern.ipc.somaxconn", &ceiling, &size, nullptr, 0) != 0 || ceiling <= 0)
        return std::nullopt;
    return ceiling;
#elifdef __linux__
    auto setting = std::ifstream { "/proc/sys/net/core/somaxconn" };
    auto ceiling = 0;
    if (!(setting >> ceiling) || ceiling <= 0)
        return std::nullopt;
    return ceiling;
#else
    return std::nullopt;
#endif
}

std::optional<int> listenQueueLimit(IListener const& listener)
{
#ifdef __linux__
    // A listening socket's TCP_INFO reports sk_max_ack_backlog in tcpi_sacked: the limit `listen`
    // set, after the kernel lowered it to net.core.somaxconn.
    auto const handle = nativeHandleOf(listener);
    if (handle == platform::InvalidHandle)
        return std::nullopt;
    auto info = tcp_info {};
    auto length = static_cast<socklen_t>(sizeof(info));
    if (::getsockopt(handle, IPPROTO_TCP, TCP_INFO, &info, &length) != 0)
        return std::nullopt;
    return static_cast<int>(info.tcpi_sacked);
#else
    static_cast<void>(listener);
    return std::nullopt;
#endif
}

} // namespace core::net::testing
