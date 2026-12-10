// SPDX-License-Identifier: Apache-2.0

/// @file
/// The POSIX socket-option rows, and the two `int`-option calls beneath them.
///
/// **The `#if`s below choose constants inside the data, never a branch in logic** (P13 ruling R11):
/// Linux doubles a buffer size it is given and reports the doubled value, the BSDs and macOS do
/// not, and macOS spells the keepalive idle time `TCP_KEEPALIVE` where the others say
/// `TCP_KEEPIDLE`. A system that lacks a keepalive option -- Mac OS X before 10.8 has no
/// `TCP_KEEPINTVL` or `TCP_KEEPCNT` (core-cpp#96), and a system with neither `TCP_KEEPIDLE` nor
/// `TCP_KEEPALIVE` has no idle time -- gets no row for it, which then reads as `Unsupported`, as any
/// option the platform lacks does. On every platform CI builds, `TcpSocket_test`'s "one row per
/// option and family" case still requires every row, so a header that stopped defining one of these
/// would fail there rather than silently lose the row: do not loosen that test for such a system.

#include <core/net/SocketOption.hpp>
#include <core/net/detail/SocketErrors.hpp>
#include <core/net/detail/SocketOptionAccess.hpp>

#include <sys/socket.h>

#include <array>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <expected>
#include <span>

#include <netinet/in.h>
#include <netinet/tcp.h>

namespace core::net
{

namespace
{
#ifdef __linux__
    /// Linux stores twice the buffer size it is given, and `getsockopt` reports the doubled value
    /// (socket(7)).
    constexpr auto BufferScale = OptionScale::KernelDoubles;

    /// Linux caps a buffer at `rmem_max`/`wmem_max` itself, silently, so any `int` is taken.
    constexpr std::uint64_t BufferMaximum = INT_MAX;
#elifdef __APPLE__
    constexpr auto BufferScale = OptionScale::Identity;

    /// macOS refuses (`ENOBUFS`) a buffer above `kern.ipc.maxsockbuf` scaled by
    /// `MCLBYTES / (MSIZE + MCLBYTES)`: 7456540 bytes at the default 8 MiB. A documented row value
    /// rather than a runtime query, and conservative: 4 MiB stays under the default with room, at
    /// the price of clamping below a limit an administrator raised.
    constexpr std::uint64_t BufferMaximum = std::uint64_t { 4 } * 1024U * 1024U;
#else
    constexpr auto BufferScale = OptionScale::Identity;

    /// FreeBSD and the other BSDs refuse above the same scaled `kern.ipc.maxsockbuf`, whose default
    /// is 2 MiB (1864135 bytes after scaling); 1 MiB stays under it, as macOS's row does.
    constexpr std::uint64_t BufferMaximum = std::uint64_t { 1024 } * 1024U;
#endif

    /// The keepalive limits Linux enforces (`MAX_TCP_KEEPIDLE`, `MAX_TCP_KEEPINTVL`,
    /// `MAX_TCP_KEEPCNT`), which the BSDs and macOS take too: one bound for every POSIX system.
#if defined(TCP_KEEPIDLE) || defined(TCP_KEEPALIVE) || defined(TCP_KEEPINTVL)
    constexpr std::uint64_t KeepAliveTimeMaximum = 32'767; // the idle time's and the interval's rows
#endif
#ifdef TCP_KEEPCNT
    constexpr std::uint64_t KeepAliveCountMaximum = 127; // only the count's rows use it
#endif

    /// A hop limit is one octet on the wire.
    constexpr std::uint64_t HopLimitMaximum = 255;

#ifdef TCP_KEEPIDLE
    constexpr int KeepAliveIdle = TCP_KEEPIDLE;
#elifdef TCP_KEEPALIVE
    constexpr int KeepAliveIdle = TCP_KEEPALIVE; // macOS: the same option, under its older name
#endif

    /// One row per option and family; the families differ only in the hop limit.
    constexpr auto Rows = std::array {
        // clang-format off
        SocketOptionRow { SocketOption::ReceiveBufferSize, AddressFamily::Ipv4, SOL_SOCKET,   SO_RCVBUF,         BufferScale, BufferMaximum },
        SocketOptionRow { SocketOption::SendBufferSize,    AddressFamily::Ipv4, SOL_SOCKET,   SO_SNDBUF,         BufferScale, BufferMaximum },
        SocketOptionRow { SocketOption::UnicastHopLimit,   AddressFamily::Ipv4, IPPROTO_IP,   IP_TTL,            OptionScale::Identity, HopLimitMaximum },
        SocketOptionRow { SocketOption::KeepAliveEnabled,  AddressFamily::Ipv4, SOL_SOCKET,   SO_KEEPALIVE,      OptionScale::Flag, 1 },
#if defined(TCP_KEEPIDLE) || defined(TCP_KEEPALIVE)
        SocketOptionRow { SocketOption::KeepAliveIdleTime, AddressFamily::Ipv4, IPPROTO_TCP,  KeepAliveIdle,     OptionScale::Seconds, KeepAliveTimeMaximum },
#endif
#ifdef TCP_KEEPINTVL
        SocketOptionRow { SocketOption::KeepAliveInterval, AddressFamily::Ipv4, IPPROTO_TCP,  TCP_KEEPINTVL,     OptionScale::Seconds, KeepAliveTimeMaximum },
#endif
#ifdef TCP_KEEPCNT
        SocketOptionRow { SocketOption::KeepAliveCount,    AddressFamily::Ipv4, IPPROTO_TCP,  TCP_KEEPCNT,       OptionScale::Identity, KeepAliveCountMaximum },
#endif
        SocketOptionRow { SocketOption::ReceiveBufferSize, AddressFamily::Ipv6, SOL_SOCKET,   SO_RCVBUF,         BufferScale, BufferMaximum },
        SocketOptionRow { SocketOption::SendBufferSize,    AddressFamily::Ipv6, SOL_SOCKET,   SO_SNDBUF,         BufferScale, BufferMaximum },
        SocketOptionRow { SocketOption::UnicastHopLimit,   AddressFamily::Ipv6, IPPROTO_IPV6, IPV6_UNICAST_HOPS, OptionScale::Identity, HopLimitMaximum },
        SocketOptionRow { SocketOption::KeepAliveEnabled,  AddressFamily::Ipv6, SOL_SOCKET,   SO_KEEPALIVE,      OptionScale::Flag, 1 },
#if defined(TCP_KEEPIDLE) || defined(TCP_KEEPALIVE)
        SocketOptionRow { SocketOption::KeepAliveIdleTime, AddressFamily::Ipv6, IPPROTO_TCP,  KeepAliveIdle,     OptionScale::Seconds, KeepAliveTimeMaximum },
#endif
#ifdef TCP_KEEPINTVL
        SocketOptionRow { SocketOption::KeepAliveInterval, AddressFamily::Ipv6, IPPROTO_TCP,  TCP_KEEPINTVL,     OptionScale::Seconds, KeepAliveTimeMaximum },
#endif
#ifdef TCP_KEEPCNT
        SocketOptionRow { SocketOption::KeepAliveCount,    AddressFamily::Ipv6, IPPROTO_TCP,  TCP_KEEPCNT,       OptionScale::Identity, KeepAliveCountMaximum },
#endif
        // clang-format on
    };

    constexpr auto ReuseAddress =
        std::array { detail::NativeOption { .level = SOL_SOCKET, .name = SO_REUSEADDR } };
} // namespace

std::span<SocketOptionRow const> socketOptionTable() noexcept
{
    return Rows;
}

namespace detail
{
    std::span<NativeOption const> reuseAddressOptions() noexcept
    {
        return ReuseAddress;
    }

    std::expected<int, NetError> getIntOption(platform::NativeHandle socket, NativeOption option)
    {
        auto value = 0;
        auto length = static_cast<socklen_t>(sizeof(value));
        if (::getsockopt(socket, option.level, option.name, &value, &length) != 0)
            return std::unexpected(socketError(errno, "getsockopt"));
        return value;
    }

    std::expected<void, NetError> setIntOption(platform::NativeHandle socket, NativeOption option, int value)
    {
        if (::setsockopt(socket, option.level, option.name, &value, sizeof(value)) != 0)
            return std::unexpected(socketError(errno, "setsockopt"));
        return {};
    }
} // namespace detail

} // namespace core::net
