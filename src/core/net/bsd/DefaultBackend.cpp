// SPDX-License-Identifier: Apache-2.0
///
/// Which backend macOS and the BSDs build: kqueue by preference, poll(2) beside it.
/// CMake compiles exactly one DefaultBackend.cpp — this one here — which is how no
/// `#ifdef` chooses a backend (Ruling R40).
#include <core/net/IoBackend.hpp>
#include <core/net/bsd/KqueueBackend.hpp>
#include <core/net/detail/BackendNotBuilt.hpp>
#include <core/net/posix/PollBackend.hpp>

#include <expected>
#include <memory>

namespace core::net
{

BackendKind preferredBackendKind() noexcept
{
    return BackendKind::Kqueue;
}

std::expected<std::unique_ptr<IoBackend>, NetError> makeBackend(BackendKind kind)
{
    switch (kind)
    {
        case BackendKind::Poll: return PollBackend::create();

        case BackendKind::Kqueue: return KqueueBackend::create();

        // Not built here: epoll is Linux's, IOCP is Windows'.
        case BackendKind::Epoll:
        case BackendKind::Iocp:

        // Reachable everywhere, and not through here — see posix/DefaultBackend.cpp.
        case BackendKind::HostDriven:
        case BackendKind::Scripted:
        case BackendKind::Null: return std::unexpected(detail::backendNotBuilt());

        case BackendKind::Last: break;
    }
    return std::unexpected(detail::backendNotBuilt());
}

std::expected<std::unique_ptr<IoBackend>, NetError> makeDefaultBackend()
{
    // poll(2) is always available and behaviourally identical, just costlier. The
    // fallback is silent by design: a caller has nothing to decide.
    return makeBackend(preferredBackendKind()).or_else([](NetError const&) {
        return makeBackend(BackendKind::Poll);
    });
}

} // namespace core::net
