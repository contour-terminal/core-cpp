// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace core::tui
{

/// @brief How much of the waiting input one read of a @c TerminalInput takes.
///
/// It matters to an application that hands its terminal to other programs, as a shell does. What
/// the user typed behind Enter can be input of the program that the line starts, and an
/// application that has read it cannot give it back: a password typed early would come out as the
/// next command, although the program that asks for it would have thrown it away.
enum class ReadExtent : std::uint8_t
{
    Everything, ///< All that waits, up to the size of a buffer (the default).
    Line,       ///< No further than Enter, outside of a bracketed paste. Only on POSIX: a Windows
                ///< console is still read as with @c Everything.
};

} // namespace core::tui
