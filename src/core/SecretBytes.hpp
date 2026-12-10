// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// `SecretBytes`: a copy of a secret -- a key, a MAC key, a password -- in a buffer it owns and wipes
/// with `secureZero` before it lets it go.

#include <core/Assert.hpp>
#include <core/ConstantTime.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>

namespace core
{

/// A secret's bytes, copied once into a heap buffer this object owns, and wiped before that buffer
/// is freed: when the object is destroyed, and when a move assignment replaces it.
///
/// **It is never copied.** It is move-only, and a move hands the one buffer over: no second copy is
/// made, and the moved-from object owns nothing. A function that must keep the secret past its
/// caller -- a coroutine, an operation offloaded to another thread -- takes it by value, and the
/// wipe follows the buffer wherever it is destroyed, on every path that frees it.
///
/// **What is out of its reach:** the caller's own copy of the bytes it was built from, and the
/// copies a reader of @c data() makes. Its size is not secret. The buffer is neither locked into
/// memory (`mlock`) nor excluded from core dumps, so it may be swapped out or dumped while it is
/// held; wiping shortens that window, nothing more.
class SecretBytes
{
  public:
    /// Clears the bytes it is handed, before they are freed. @c secureZero by default; a test hands
    /// a recorder to watch the wipe.
    using Wipe = void (*)(std::span<std::byte>) noexcept;

    /// Copies @p bytes into a buffer of its own.
    /// @param bytes The secret. The caller's copy stays the caller's to wipe.
    /// @param wipe What clears the buffer before it is freed; never null.
    /// @throws std::bad_alloc Where the buffer cannot be allocated.
    explicit SecretBytes(std::span<std::byte const> bytes, Wipe wipe = &secureZero):
        _bytes { bytes.empty() ? nullptr : std::make_unique_for_overwrite<std::byte[]>(bytes.size()) },
        _size { bytes.size() },
        _wipe { wipe }
    {
        Require(wipe != nullptr);
        std::ranges::copy(bytes, _bytes.get());
    }

    /// Takes @p other's buffer over; @p other owns nothing afterwards.
    /// @param other What to move from.
    SecretBytes(SecretBytes&& other) noexcept:
        _bytes { std::move(other._bytes) }, _size { std::exchange(other._size, 0) }, _wipe { other._wipe }
    {
    }

    /// Wipes and frees this buffer, then takes @p other's over; @p other owns nothing afterwards.
    /// @param other What to move from.
    /// @return This.
    SecretBytes& operator=(SecretBytes&& other) noexcept
    {
        if (this != &other)
        {
            release();
            _bytes = std::move(other._bytes);
            _size = std::exchange(other._size, 0);
            _wipe = other._wipe;
        }
        return *this;
    }

    SecretBytes(SecretBytes const&) = delete;
    SecretBytes& operator=(SecretBytes const&) = delete;

    /// Wipes the buffer, then frees it.
    ~SecretBytes() { release(); }

    /// @return The first byte; null where nothing is held.
    [[nodiscard]] std::byte const* data() const noexcept { return _bytes.get(); }

    /// @return How many bytes are held.
    [[nodiscard]] std::size_t size() const noexcept { return _size; }

    /// @return Whether nothing is held: built from no bytes, or moved from.
    [[nodiscard]] bool empty() const noexcept { return _size == 0; }

    /// @return The first byte, so the bytes are a contiguous range and convert to a
    ///         `std::span<std::byte const>`.
    [[nodiscard]] std::byte const* begin() const noexcept { return _bytes.get(); }

    /// @return One past the last byte.
    [[nodiscard]] std::byte const* end() const noexcept { return _bytes.get() + _size; }

  private:
    /// Wipes the buffer and frees it, leaving nothing held.
    void release() noexcept
    {
        if (_bytes)
            _wipe(std::span { _bytes.get(), _size });
        _bytes.reset();
        _size = 0;
    }

    std::unique_ptr<std::byte[]> _bytes;
    std::size_t _size;
    Wipe _wipe;
};

} // namespace core
