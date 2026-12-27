// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file Wakeup.hpp
/// @brief Cross-platform wakeup primitive for inter-thread signaling.

#include <core/platform/PlatformError.hpp>
#include <core/platform/PlatformExport.hpp>
#include <core/platform/Types.hpp>

#include <expected>

namespace core::platform
{

/// Platform-independent wakeup primitive for cross-thread signaling.
///
/// On Linux: wraps an eventfd (optimal, single fd).
/// On other UNIX: wraps a self-pipe pair.
/// On Windows: wraps a manual-reset Event (HANDLE).
///
/// Usage: one thread calls signal() to wake another thread that is
/// blocked in TerminalInput::poll() or WaitForMultipleObjects().
class CORE_PLATFORM_API Wakeup
{
  public:
    /// @brief Creates the wakeup channel: an eventfd on Linux, a self-pipe on other UNIX systems,
    ///        a manual-reset event on Windows.
    /// @return The wakeup, or @c PlatformError::PipeCreationFailed when the process or the system has
    ///         run out of descriptors, handles or kernel memory.
    [[nodiscard]] static std::expected<Wakeup, PlatformError> create();

    ~Wakeup();

    Wakeup(Wakeup const&) = delete;
    Wakeup& operator=(Wakeup const&) = delete;

    /// Moves the channel. @p other must not be used again but to be destroyed or assigned to, and no
    /// other thread may hold its address: move a wakeup before it is given to anybody.
    /// @param other The wakeup to take over.
    Wakeup(Wakeup&& other) noexcept;

    /// Takes over @p other's channel, under the same conditions; what this one held is closed with
    /// @p other.
    /// @param other The wakeup to take over.
    /// @return This wakeup.
    Wakeup& operator=(Wakeup&& other) noexcept;

    /// @brief Signals the wakeup, unblocking any thread waiting on it.
    void signal() const;

    /// @brief Resets the signaled state (called after draining).
    void reset() const;

    /// @brief Returns the platform-native handle for poll()/WaitForMultipleObjects().
    [[nodiscard]] auto nativeHandle() const noexcept -> NativeHandle;

  private:
    Wakeup() = default;

    NativeHandle _handle = InvalidHandle;
#if !defined(_WIN32) && !defined(__linux__)
    NativeHandle _writeFd = InvalidHandle; ///< Write end for self-pipe (non-Linux UNIX).
#endif
};

} // namespace core::platform
