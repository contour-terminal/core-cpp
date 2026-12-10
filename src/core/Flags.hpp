// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <compare>
#include <cstddef>
#include <format>
#include <initializer_list>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>

namespace core
{

/// Provides a type-safe way to handle flags.
///
/// Usage:
///
///     enum class FlagType
///     {
///         Flag1 = 1 << 0,
///         Flag2 = 1 << 1,
///         Flag3 = 1 << 2,
///     };
///     using MyFlags = core::Flags<FlagType>;
///     MyFlags f;
///     f.enable(FlagType::Flag1);
///     if (f & FlagType::Flag1) { ... }
///
template <typename FlagType>
class Flags
{
  public:
    /// The integer type the flags are stored in.
    using value_type = std::underlying_type_t<FlagType>;

    /// Constructs a set holding only @p flag.
    constexpr Flags(FlagType flag) noexcept: _value(static_cast<value_type>(flag)) {}
    /// Constructs a set holding every flag in @p bits.
    constexpr Flags(std::initializer_list<FlagType> bits) noexcept
    {
        for (auto const bit: bits)
            enable(bit);
    }
    /// Constructs the empty set.
    constexpr Flags() noexcept = default;
    /// Move-constructs from another set.
    constexpr Flags(Flags&&) noexcept = default;
    /// Copy-constructs from another set.
    constexpr Flags(Flags const&) noexcept = default;
    /// Move-assigns from another set.
    constexpr Flags& operator=(Flags&&) noexcept = default;
    /// Copy-assigns from another set.
    constexpr Flags& operator=(Flags const&) noexcept = default;

    /// Sets @p flag.
    constexpr void enable(FlagType flag) noexcept { _value |= static_cast<value_type>(flag); }
    /// Clears @p flag.
    constexpr void disable(FlagType flag) noexcept { _value &= ~static_cast<value_type>(flag); }

    /// Sets every flag in @p flags.
    constexpr void enable(Flags<FlagType> flags) noexcept { _value |= flags._value; }

    /// Clears every flag in @p flags.
    constexpr void disable(Flags<FlagType> flags) noexcept { _value &= ~flags._value; }

    /// Tests for existence of all given flags to be present.
    /// @return true if all flags are set in this flags set, false otherwise.
    [[nodiscard]] constexpr bool contains(Flags<FlagType> flags) const noexcept
    {
        return (_value & flags.value()) == flags.value();
    }

    /// @return Whether @p flag is set.
    [[nodiscard]] constexpr bool test(FlagType flag) const noexcept { return contains(flag); }

    /// @return The flags set both here and in @p other.
    [[nodiscard]] constexpr Flags<FlagType> operator&(Flags<FlagType> other) const noexcept
    {
        return Flags<FlagType>::fromValue(_value & other.value());
    }

    /// Sets every flag in @p flags.
    constexpr Flags& operator|=(Flags<FlagType> flags) noexcept
    {
        _value |= flags._value;
        return *this;
    }

    /// Sets @p flag.
    constexpr Flags& operator|=(FlagType flag) noexcept
    {
        enable(flag);
        return *this;
    }

    /// Intersects with @p flags, exactly as operator& does.
    ///
    /// This was disable(), which cleared the named flag instead: the complement of what the
    /// binary operator answers.
    constexpr Flags& operator&=(Flags<FlagType> flags) noexcept
    {
        _value &= flags._value;
        return *this;
    }

    /// Keeps at most @p flag, clearing every other flag.
    constexpr Flags& operator&=(FlagType flag) noexcept
    {
        _value &= static_cast<value_type>(flag);
        return *this;
    }

    /// @return Whether no flag is set.
    [[nodiscard]] constexpr bool none() const noexcept { return _value == 0; }
    /// @return Whether at least one flag is set.
    [[nodiscard]] constexpr bool any() const noexcept { return _value != 0; }

    /// @return Whether at least one flag of @p other is set here.
    [[nodiscard]] constexpr bool any(Flags<FlagType> other) const noexcept
    {
        return (_value & other.value()) != 0;
    }

    /// @return Whether no flag is set.
    [[nodiscard]] constexpr bool operator!() const noexcept { return _value == 0; }
    /// @return Whether at least one flag is set.
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return _value != 0; }

    /// @return The flags as their raw bit pattern.
    [[nodiscard]] constexpr value_type value() const noexcept { return _value; }

    /// Constructs a set from a raw bit pattern, as value() returns it.
    /// @param value The bit pattern.
    /// @return The set those bits describe.
    [[nodiscard]] static constexpr Flags<FlagType> fromValue(value_type value) noexcept
    {
        auto result = Flags<FlagType> {};
        result._value = value;
        return result;
    }

    /// @return A copy with @p other set as well.
    [[nodiscard]] constexpr Flags<FlagType> with(FlagType other) const noexcept
    {
        return Flags<FlagType>::fromValue(_value | static_cast<value_type>(other));
    }

    /// @return A copy with every flag of @p other set as well.
    [[nodiscard]] constexpr Flags<FlagType> with(Flags<FlagType> other) const noexcept
    {
        return Flags<FlagType>::fromValue(_value | other.value());
    }

    /// @return The flags set both here and in @p other.
    [[nodiscard]] constexpr Flags<FlagType> intersect(Flags<FlagType> other) const noexcept
    {
        return Flags<FlagType>::fromValue(_value & other.value());
    }

    /// @return A copy with every flag of @p other cleared.
    [[nodiscard]] constexpr Flags<FlagType> without(Flags<FlagType> other) const noexcept
    {
        return Flags<FlagType>::fromValue(_value & ~other.value());
    }

    /// Orders two sets by their raw bit patterns.
    [[nodiscard]] constexpr auto operator<=>(Flags<FlagType> const& other) const noexcept = default;

    /// @return The flags set here or in @p other.
    [[nodiscard]] constexpr Flags<FlagType> operator|(Flags<FlagType> other) const noexcept
    {
        return Flags<FlagType>::fromValue(_value | other.value());
    }

    /// @return A copy with @p other set as well.
    [[nodiscard]] constexpr Flags<FlagType> operator|(FlagType other) const noexcept
    {
        return Flags<FlagType>::fromValue(_value | static_cast<value_type>(other));
    }

    /// Folds the set flags, lowest bit first, into an accumulator.
    /// @param init The initial accumulator.
    /// @param f Called as `f(accumulator, flag)` for each set flag; returns the next accumulator.
    /// @return The final accumulator.
    [[nodiscard]] auto reduce(auto init, auto f) const
    {
        auto result = std::move(init);
        for (auto const i: std::views::iota(std::size_t { 0 }, sizeof(FlagType) * 8))
            if (auto const flag = static_cast<FlagType>(value_type { 1 } << i); test(flag))
                result = f(std::move(result), flag);
        return result;
    }

  private:
    value_type _value = 0;
};

} // namespace core

/// Formats a core::Flags as its set flags' names joined by `|`, each formatted as the enum formats it.
template <typename Enum>
struct std::formatter<core::Flags<Enum>>: public std::formatter<std::string>
{
    /// Writes @p flags to @p ctx.
    auto format(core::Flags<Enum> const& flags, auto& ctx) const
    {
        std::string result;
        for (auto const i: std::views::iota(std::size_t { 0 }, sizeof(Enum) * 8))
        {
            auto const flag = static_cast<Enum>(std::underlying_type_t<Enum> { 1 } << i);
            if (!flags.test(flag))
                continue;

            // We assume that only valid enum values resulting into non-empty strings.
            auto const element = std::format("{}", flag);
            if (element.empty())
                continue;

            if (!result.empty())
                result += '|';

            result += element;
        }
        return formatter<std::string>::format(result, ctx);
    }
};
