// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace core::tui
{

/// @brief What becomes of keys that were typed while another program had the terminal, or behind
/// the Enter that starts one.
///
/// It matters to an application that hands its terminal to other programs, as a shell does.
enum class TypedAhead : std::uint8_t
{
    /// Entering and leaving raw mode throws away what waits (the default).
    Dropped,

    /// It stays for whoever reads next, as in other shells: the application after
    /// @c TerminalInput::resume(), or a program that it starts after @c TerminalInput::suspend().
    ///
    /// For that, on POSIX one read goes no further than Enter, outside of a bracketed paste. An
    /// application that had read more could not give it back: a password typed early would come out
    /// as its next line, although the program that asks for it would have thrown it away.
    ///
    /// The price:
    /// - The terminal is asked for fewer of its key reports (@c protocols::EnableCsiUPlainKeys), so
    ///   that Enter, Tab, Backspace and text arrive as plain bytes, which a program understands. A
    ///   terminal that reports Shift+Enter only with all keys as escape codes sends it as Enter.
    /// - A late report of the terminal, such as one of the mouse, can reach the program.
    ///
    /// A Windows console throws nothing away with either value, and is read the same with both.
    Kept,
};

} // namespace core::tui
