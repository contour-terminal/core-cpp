// SPDX-License-Identifier: Apache-2.0
#include <core/platform/Wakeup.hpp>

#include <expected>
#include <utility>

#include <windows.h>

namespace core::platform
{

std::expected<Wakeup, PlatformError> Wakeup::create()
{
    // Manual-reset event: stays signaled until ResetEvent() is called.
    auto* const event = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    if (event == nullptr)
        return std::unexpected(PlatformError::PipeCreationFailed);
    auto wakeup = Wakeup {};
    wakeup._handle = event;
    return wakeup;
}

Wakeup::Wakeup(Wakeup&& other) noexcept: _handle { std::exchange(other._handle, InvalidHandle) }
{
}

Wakeup& Wakeup::operator=(Wakeup&& other) noexcept
{
    // Swapped, so that what this held is closed with @p other.
    std::swap(_handle, other._handle);
    return *this;
}

Wakeup::~Wakeup()
{
    if (_handle != InvalidHandle)
        CloseHandle(_handle);
}

void Wakeup::signal() const
{
    SetEvent(_handle);
}

void Wakeup::reset() const
{
    ResetEvent(_handle);
}

auto Wakeup::nativeHandle() const noexcept -> NativeHandle
{
    return _handle;
}

} // namespace core::platform
