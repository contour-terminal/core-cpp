// SPDX-License-Identifier: Apache-2.0
#include <core/platform/Wakeup.hpp>

#include <cerrno>
#include <expected>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

namespace core::platform
{

std::expected<Wakeup, PlatformError> Wakeup::create()
{
    int fds[2] {};
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    // macOS and BSDs may not have pipe2, use pipe + fcntl.
    if (::pipe(fds) != 0)
        return std::unexpected(PlatformError::PipeCreationFailed);
    ::fcntl(fds[0], F_SETFL, ::fcntl(fds[0], F_GETFL) | O_NONBLOCK);
    ::fcntl(fds[1], F_SETFL, ::fcntl(fds[1], F_GETFL) | O_NONBLOCK);
    ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
#else
    if (::pipe2(fds, O_NONBLOCK | O_CLOEXEC) != 0)
        return std::unexpected(PlatformError::PipeCreationFailed);
#endif
    auto wakeup = Wakeup {};
    wakeup._handle = fds[0];  // read end
    wakeup._writeFd = fds[1]; // write end
    return wakeup;
}

Wakeup::Wakeup(Wakeup&& other) noexcept:
    _handle { std::exchange(other._handle, InvalidHandle) },
    _writeFd { std::exchange(other._writeFd, InvalidHandle) }
{
}

Wakeup& Wakeup::operator=(Wakeup&& other) noexcept
{
    // Swapped, so that what this held is closed with @p other.
    std::swap(_handle, other._handle);
    std::swap(_writeFd, other._writeFd);
    return *this;
}

Wakeup::~Wakeup()
{
    if (_handle != InvalidHandle)
        ::close(_handle);
    if (_writeFd != InvalidHandle)
        ::close(_writeFd);
}

void Wakeup::signal() const
{
    auto const byte = char { 1 };
    while (::write(_writeFd, &byte, 1) == -1)
    {
        if (errno == EINTR)
            continue;
        break; // EAGAIN means pipe buffer is full — already signaled.
    }
}

void Wakeup::reset() const
{
    auto buf = char {};
    // Drain all bytes from the read end.
    while (::read(_handle, &buf, 1) > 0)
        ;
}

auto Wakeup::nativeHandle() const noexcept -> NativeHandle
{
    return _handle;
}

} // namespace core::platform
