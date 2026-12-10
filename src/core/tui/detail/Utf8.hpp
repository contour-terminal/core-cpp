// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// Encoding a code point as UTF-8, and stepping a byte offset over whole UTF-8 sequences: what the
/// text fields (InputField, InputDialog) need to edit a std::string buffer by character, never
/// leaving half a sequence behind.

#include <cstddef>
#include <string>
#include <string_view>

namespace core::tui::detail
{

/// @brief Encodes a Unicode code point as UTF-8.
/// @param cp The code point.
/// @return Its UTF-8 sequence, or an empty string for a value past U+10FFFF.
[[nodiscard]] inline auto encodeUtf8(char32_t cp) -> std::string
{
    auto result = std::string {};
    if (cp < 0x80)
    {
        result += static_cast<char>(cp);
    }
    else if (cp < 0x800)
    {
        result += static_cast<char>(0xC0 | (cp >> 6));
        result += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000)
    {
        result += static_cast<char>(0xE0 | (cp >> 12));
        result += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        result += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x110000)
    {
        result += static_cast<char>(0xF0 | (cp >> 18));
        result += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        result += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        result += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return result;
}

/// @brief Advances past one UTF-8 sequence.
/// @param s UTF-8 encoded text.
/// @param pos A byte offset into @p s.
/// @return The offset of the next sequence's lead byte, or @p s's size; @p pos at the end stays.
[[nodiscard]] inline auto nextUtf8(std::string_view s, std::size_t pos) -> std::size_t
{
    if (pos >= s.size())
        return pos;
    ++pos;
    while (pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
        ++pos;
    return pos;
}

/// @brief Moves back one UTF-8 sequence.
/// @param s UTF-8 encoded text.
/// @param pos A byte offset into @p s.
/// @return The offset of the previous sequence's lead byte; 0 stays 0.
[[nodiscard]] inline auto prevUtf8(std::string_view s, std::size_t pos) -> std::size_t
{
    if (pos == 0)
        return 0;
    --pos;
    while (pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
        --pos;
    return pos;
}

} // namespace core::tui::detail
