// SPDX-License-Identifier: Apache-2.0
#include <core/net/SocketAddress.hpp>

#include <array>
#include <cerrno>
#include <span>

#include <netdb.h>

namespace core::net
{

namespace
{
#if defined(__FreeBSD__) && !defined(EAI_NODATA)
    /// FreeBSD's retired `EAI_NODATA`: its `netdb.h` has it under `#if 0`, but `gai_strerror` still
    /// describes the value, so the table holds a row for it.
    constexpr auto FreeBsdObsoleteNoData = 7;
#endif
#if defined(__FreeBSD__) && !defined(EAI_ADDRFAMILY)
    /// FreeBSD's retired `EAI_ADDRFAMILY`, kept the same way.
    constexpr auto FreeBsdObsoleteAddrFamily = 1;
#endif

    /// Every `EAI_*` code a POSIX libc defines, classified. The codes only some libcs define are
    /// guarded by their own macro, which is the per-OS choice: glibc and macOS name `EAI_NODATA` and
    /// `EAI_ADDRFAMILY`, macOS alone `EAI_BADHINTS` and `EAI_PROTOCOL`, glibc alone the
    /// `getaddrinfo_a` codes. `posix/ResolverErrors_test.cpp` asks `gai_strerror` which codes this
    /// libc knows and fails on one without a row.
    constexpr auto ResolverErrors = std::array {
        // No such name, or no address for it: WASI's `name-unresolvable`. `EAI_NODATA` is a name
        // with no address at all, `EAI_ADDRFAMILY` one with none of the asked family -- with
        // `AF_UNSPEC`, the same thing.
        ResolverErrorRow { .gaiCode = EAI_NONAME, .code = NetErrorCode::NameNotFound },
#ifdef EAI_NODATA
        ResolverErrorRow { .gaiCode = EAI_NODATA, .code = NetErrorCode::NameNotFound },
#elifdef __FreeBSD__
        ResolverErrorRow { .gaiCode = FreeBsdObsoleteNoData, .code = NetErrorCode::NameNotFound },
#endif
#ifdef EAI_ADDRFAMILY
        ResolverErrorRow { .gaiCode = EAI_ADDRFAMILY, .code = NetErrorCode::NameNotFound },
#elifdef __FreeBSD__
        ResolverErrorRow { .gaiCode = FreeBsdObsoleteAddrFamily, .code = NetErrorCode::NameNotFound },
#endif
        // The name server did not answer now: WASI's `temporary-resolver-failure`.
        ResolverErrorRow { .gaiCode = EAI_AGAIN, .code = NetErrorCode::ResolverTemporaryFailure },
        // The name server answered that it cannot: WASI's `permanent-resolver-failure`.
        ResolverErrorRow { .gaiCode = EAI_FAIL, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = EAI_MEMORY, .code = NetErrorCode::ResourceExhausted },
        // The cause is in errno (`detail::resolverSystemCode`).
        ResolverErrorRow { .gaiCode = EAI_SYSTEM, .code = NetErrorCode::SystemError },
        // Refusals of the request itself. The hints and the numeric service are this library's own
        // (`AF_UNSPEC`, `SOCK_STREAM`), so none of these is expected; each is permanent, and the WASI
        // mapping has no third answer for a lookup than not-found, temporary and permanent.
        ResolverErrorRow { .gaiCode = EAI_FAMILY, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = EAI_SOCKTYPE, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = EAI_BADFLAGS, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = EAI_SERVICE, .code = NetErrorCode::AddressError },
        ResolverErrorRow { .gaiCode = EAI_OVERFLOW, .code = NetErrorCode::AddressError },
#ifdef EAI_BADHINTS
        ResolverErrorRow { .gaiCode = EAI_BADHINTS, .code = NetErrorCode::AddressError },
#endif
#ifdef EAI_PROTOCOL
        ResolverErrorRow { .gaiCode = EAI_PROTOCOL, .code = NetErrorCode::AddressError },
#endif
    // glibc's `getaddrinfo_a` and IDN codes. `getaddrinfo` without `AI_IDN` returns none of them;
    // they are rows because `gai_strerror` knows them, and a row is a decision where a missing
    // one would be a guess.
#ifdef EAI_INPROGRESS
        ResolverErrorRow { .gaiCode = EAI_INPROGRESS, .code = NetErrorCode::AddressError },
#endif
#ifdef EAI_CANCELED
        ResolverErrorRow { .gaiCode = EAI_CANCELED, .code = NetErrorCode::AddressError },
#endif
#ifdef EAI_NOTCANCELED
        ResolverErrorRow { .gaiCode = EAI_NOTCANCELED, .code = NetErrorCode::AddressError },
#endif
#ifdef EAI_ALLDONE
        ResolverErrorRow { .gaiCode = EAI_ALLDONE, .code = NetErrorCode::AddressError },
#endif
#ifdef EAI_INTR
        ResolverErrorRow { .gaiCode = EAI_INTR, .code = NetErrorCode::AddressError },
#endif
#ifdef EAI_IDN_ENCODE
        ResolverErrorRow { .gaiCode = EAI_IDN_ENCODE, .code = NetErrorCode::AddressError },
#endif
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
        return gaiCode == EAI_SYSTEM ? errno : 0;
    }
} // namespace detail

} // namespace core::net
