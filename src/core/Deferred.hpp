// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <core/Assert.hpp>

#include <optional>
#include <utility>

namespace core
{

/// A value that is constructed after its owner, exactly once: initialize() must not run twice.
template <typename T>
struct Deferred
{
    /// The value, empty until initialize() has run.
    std::optional<T> storage;

    /// @return Whether initialize() has run.
    [[nodiscard]] constexpr bool isInitialized() const noexcept { return storage.has_value(); }

    /// Constructs the value in place; a second call fails the precondition.
    /// @param args The arguments to T's constructor.
    template <typename... Args>
    void initialize(Args&&... args)
    {
        Require(!storage.has_value());
        storage.emplace(std::forward<Args>(args)...);
    }

    /// @return The value; throws std::bad_optional_access before initialize().
    T& get() { return storage.value(); }
    /// @return The value; throws std::bad_optional_access before initialize().
    T const& get() const { return storage.value(); }

    /// @return The value, as get() does.
    T& operator*() { return storage.value(); }
    /// @return The value, as get() does.
    T const& operator*() const { return storage.value(); }

    /// @return A pointer to the value, for member access; throws before initialize().
    T* operator->() { return &storage.value(); }
    /// @return A pointer to the value, for member access; throws before initialize().
    T const* operator->() const { return &storage.value(); }
};

} // namespace core
