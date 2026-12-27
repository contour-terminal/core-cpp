// SPDX-License-Identifier: Apache-2.0

// clang-format off
#include <winsock2.h>
#include <ws2tcpip.h>
// clang-format on

#include <core/net/SocketAddress.hpp>

#include <array>
#include <span>

namespace core::net
{

namespace
{
    /// Every code Winsock's `getaddrinfo` returns, classified: its documented return values, which
    /// its `EAI_*` macros spell, plus `WSANO_DATA` (a name with no address, which it answers in
    /// practice) and `WSANOTINITIALISED`. `windows/ResolverErrors_test.cpp` holds the table to that
    /// list, whole.
    constexpr auto ResolverErrors = std::array {
        // No such name, or no address for it: WASI's `name-unresolvable`.
        ResolverErrorRow { .gaiCode = WSAHOST_NOT_FOUND, .code = NetErrorCode::NameNotFound },
        ResolverErrorRow { .gaiCode = WSANO_DATA, .code = NetErrorCode::NameNotFound },
        // The name server did not answer now: WASI's `temporary-resolver-failure`.
        ResolverErrorRow { .gaiCode = WSATRY_AGAIN, .code = NetErrorCode::ResolverTemporaryFailure },
        // The name server answered that it cannot: WASI's `permanent-resolver-failure`.
        ResolverErrorRow { .gaiCode = WSANO_RECOVERY, .code = NetErrorCode::AddressError },
        // Refusals of the request itself (`EAI_BADFLAGS`, `EAI_SERVICE`), and the two secure-name
        // answers (`EAI_NOSECURENAME`, `EAI_IPSECPOLICY`): permanent.
        ResolverErrorRow { .gaiCode = WSAEINVAL, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = WSATYPE_NOT_FOUND, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = WSA_SECURE_HOST_NOT_FOUND, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = WSA_IPSEC_NAME_POLICY_ERROR, .code = NetErrorCode::AddressError },
        // A family or socket type refused (`EAI_FAMILY`, `EAI_SOCKTYPE`): the hints are this
        // library's own, so permanent, as on POSIX.
        ResolverErrorRow { .gaiCode = WSAEAFNOSUPPORT, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = WSAESOCKTNOSUPPORT, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = WSA_NOT_ENOUGH_MEMORY, .code = NetErrorCode::ResourceExhausted },
        ResolverErrorRow { .gaiCode = WSANOTINITIALISED, .code = NetErrorCode::SystemError },
    };
} // namespace

std::span<ResolverErrorRow const> resolverErrorTable() noexcept
{
    return ResolverErrors;
}

namespace detail
{
    int resolverSystemCode(int gaiCode) noexcept
    {
        // Winsock's resolver codes are WSAGetLastError values.
        return gaiCode;
    }
} // namespace detail

} // namespace core::net
