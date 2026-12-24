// SPDX-License-Identifier: Apache-2.0
//
// What a POSIX TerminalInput takes from the terminal and what it leaves there: for the next read,
// or for a program that has the terminal between suspend() and resume(). A pseudo-terminal stands
// in for standard input, as in TerminalHangup_test.cpp, since only a terminal has a canonical mode
// and keeps what was typed ahead.

#include <core/platform/UniqueFd.hpp>
#include <core/tui/InputEvent.hpp>
#include <core/tui/TerminalInput.hpp>
#include <core/tui/TerminalProtocols.hpp>
#include <core/tui/TypedAhead.hpp>
#include <core/tui/posix/StandardStreamRedirect.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <ranges>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

using core::platform::UniqueFd;
using core::tui::InputEvent;
using core::tui::TerminalInput;
using core::tui::TypedAhead;
using core::tui::test::StandardStreamRedirect;

namespace
{

/// How long the terminal may take to pass on what was typed.
constexpr auto TypingTimeoutMs = 5000;

/// The events as text: a key as its character, both Enters as `~`, a paste in brackets. Others, such as
/// the reports of a terminal, are left out.
std::string textOf(std::vector<InputEvent> const& events)
{
    auto text = std::string {};
    for (auto const& event: events)
    {
        if (auto const* const paste = std::get_if<core::tui::PasteEvent>(&event))
            text += '[' + paste->text + ']';
        else if (auto const* const key = std::get_if<core::tui::KeyEvent>(&event))
        {
            if (hasModifier(key->modifiers, core::tui::Modifier::Shift))
                text += "(shift)";
            auto const isEnter =
                key->key == core::tui::KeyCode::Enter || key->key == core::tui::KeyCode::KpEnter;
            text += isEnter ? '~' : static_cast<char>(key->codepoint);
        }
    }
    return text;
}

/// A pseudo-terminal in canonical mode that is this process's standard input, while standard output
/// is a pipe. Skips the case if there is none.
class TypedTerminal
{
  public:
    TypedTerminal()
    {
        if (_master.get() < 0 || ::grantpt(_master.get()) != 0 || ::unlockpt(_master.get()) != 0)
            SKIP("no pseudo-terminal could be opened");
        auto name = std::array<char, 256> {};
        if (::ptsname_r(_master.get(), name.data(), name.size()) != 0)
            SKIP("the pseudo-terminal has no slave name");
        _slave = UniqueFd { ::open(name.data(), O_RDWR | O_NOCTTY) };
        auto ends = std::array { -1, -1 };
        if (_slave.get() < 0 || ::pipe(ends.data()) != 0)
            SKIP("the pseudo-terminal's slave or a pipe could not be opened");
        _outputRead = UniqueFd { ends[0] };
        _outputWrite = UniqueFd { ends[1] };
        ::fcntl(_outputRead.get(), F_SETFL, O_NONBLOCK);
    }

    [[nodiscard]] int slave() const noexcept { return _slave.get(); }
    [[nodiscard]] int output() const noexcept { return _outputWrite.get(); }

    /// Types, and waits until the last of it has arrived at the slave.
    /// @param keys What the keyboard sends.
    /// @param last What the terminal shows last when it has taken them, if it echoes.
    void type(std::string_view keys, std::string_view last = {}) const
    {
        REQUIRE(::write(_master.get(), keys.data(), keys.size()) == static_cast<ssize_t>(keys.size()));
        auto echo = std::string {};
        while (!last.empty() && !echo.contains(last))
        {
            auto watch = pollfd { .fd = _master.get(), .events = POLLIN, .revents = 0 };
            INFO("waited for the echo of " << last << ", got " << echo);
            REQUIRE(::poll(&watch, 1, TypingTimeoutMs) == 1);
            auto chunk = std::array<char, 256> {};
            auto const count = ::read(_master.get(), chunk.data(), chunk.size());
            REQUIRE(count > 0);
            echo.append(chunk.data(), static_cast<std::size_t>(count));
        }
    }

    /// Everything written to standard output since the last call.
    [[nodiscard]] std::string written() const
    {
        auto bytes = std::string {};
        auto chunk = std::array<char, 512> {};
        auto count = ::read(_outputRead.get(), chunk.data(), chunk.size());
        while (count > 0)
        {
            bytes.append(chunk.data(), static_cast<std::size_t>(count));
            count = ::read(_outputRead.get(), chunk.data(), chunk.size());
        }
        return bytes;
    }

  private:
    UniqueFd _master { ::posix_openpt(O_RDWR | O_NOCTTY) };
    UniqueFd _slave;
    UniqueFd _outputRead;
    UniqueFd _outputWrite;
};

/// Runs @p run with a TerminalInput on the terminal. It returns what it has seen, since nothing may
/// be asserted before standard output is the real one again.
template <typename Run>
auto onTerminal(TypedTerminal const& terminal, TypedAhead typedAhead, Run const& run)
{
    std::cout.flush();
    std::fflush(stdout);
    auto const inputRedirect = StandardStreamRedirect { STDIN_FILENO, terminal.slave() };
    auto const outputRedirect = StandardStreamRedirect { STDOUT_FILENO, terminal.output() };
    auto input = TerminalInput { typedAhead };
    return run(input);
}

/// Waits until something can be read, and reads once.
std::string readOnce(TerminalInput& input)
{
    auto watch = pollfd { .fd = STDIN_FILENO, .events = POLLIN, .revents = 0 };
    if (::poll(&watch, 1, TypingTimeoutMs) != 1)
        return "(nothing came)";
    return textOf(input.readReadyInput());
}

} // namespace

TEST_CASE("TerminalInput.posix.raw_mode_keeps_what_was_typed_ahead", "[tui]")
{
    // Before any TerminalInput has the terminal: finished lines, and one without its Enter.
    auto const terminal = TypedTerminal {};
    terminal.type("one\rtwo\rthr", "thr");
    auto const reads = onTerminal(terminal, TypedAhead::Kept, [](TerminalInput& input) {
        auto const isInitialized = input.initialize().has_value();
        auto result = std::vector<std::string> { isInitialized ? "ready" : "not ready" };
        for ([[maybe_unused]] auto const line: std::views::iota(0, 3))
            result.push_back(readOnce(input));
        return result;
    });
    CHECK(reads == std::vector<std::string> { "ready", "one~", "two~", "thr" });
}

TEST_CASE("TerminalInput.posix.raw_mode_drops_what_was_typed_ahead_by_default", "[tui]")
{
    // Both changes of the mode do: that to the application, and that to a program.
    auto const terminal = TypedTerminal {};
    terminal.type("one\r", "one\r\n");
    auto isInitialized = false;
    auto isWaiting = std::vector<bool> {};
    onTerminal(terminal, TypedAhead::Dropped, [&](TerminalInput& input) {
        isWaiting.push_back(input.hasWaitingInput());
        isInitialized = input.initialize().has_value();
        isWaiting.push_back(input.hasWaitingInput());
        terminal.type("two\r");
        auto watch = pollfd { .fd = STDIN_FILENO, .events = POLLIN, .revents = 0 };
        isWaiting.push_back(::poll(&watch, 1, TypingTimeoutMs) == 1);
        input.suspend();
        isWaiting.push_back(input.hasWaitingInput());
        return 0;
    });
    CHECK(isInitialized);
    CHECK(isWaiting == std::vector<bool> { true, false, true, false });
}

TEST_CASE("TerminalInput.posix.one_read_ends_at_enter_if_typed_ahead_input_is_kept", "[tui]")
{
    // The reads that it takes to get all of it, with an Enter in each of its forms.
    struct Sample
    {
        std::string_view keys;
        std::vector<std::string> reads;
    };
    auto const [keys, reads] = GENERATE(values<Sample>({
        { "ls\rcd", { "ls~", "cd" } },
        // As a terminal reports it that sends all keys as escape codes, and the one of the keypad.
        { "ls\033[13ucd", { "ls~", "cd" } },
        { "ls\033[57414ucd", { "ls~", "cd" } },
        // Shift+Enter begins a new line of the same input. The `u` of a word ends nothing.
        { "du\033[13;2ucd\rnext", { "du(shift)~cd~", "next" } },
        // Line ends in a paste are text.
        { "\033[200~one\ntwo\n\033[201~\rnext", { "[one\ntwo\n]~", "next" } },
    }));
    CAPTURE(keys);
    auto const readsWith = [&](TypedAhead typedAhead, std::size_t count) {
        auto const terminal = TypedTerminal {};
        auto result = std::vector<std::string> {};
        auto isWaiting = true;
        onTerminal(terminal, typedAhead, [&](TerminalInput& input) {
            if (!input.initialize())
                return 0;
            terminal.type(keys);
            for ([[maybe_unused]] auto const each: std::views::iota(std::size_t { 0 }, count))
                result.push_back(readOnce(input));
            isWaiting = input.hasWaitingInput();
            return 0;
        });
        CHECK_FALSE(isWaiting);
        return result;
    };
    CHECK(readsWith(TypedAhead::Kept, 2) == reads);
    CHECK(readsWith(TypedAhead::Dropped, 1) == std::vector { reads.at(0) + reads.at(1) });
}

TEST_CASE("TerminalInput.posix.suspend_leaves_the_next_line_to_the_program", "[tui]")
{
    auto const terminal = TypedTerminal {};
    terminal.type("ask\rsecret\r", "secret\r\n");
    auto line = std::string {};
    auto given = std::string {};
    auto isCanonical = false;
    onTerminal(terminal, TypedAhead::Kept, [&](TerminalInput& input) {
        if (!input.initialize())
            return 0;
        line = readOnce(input);
        input.suspend();
        // As the program would read it.
        auto mode = termios {};
        isCanonical = ::tcgetattr(STDIN_FILENO, &mode) == 0 && (mode.c_lflag & ICANON) != 0;
        auto watch = pollfd { .fd = STDIN_FILENO, .events = POLLIN, .revents = 0 };
        auto chunk = std::array<char, 64> {};
        if (::poll(&watch, 1, TypingTimeoutMs) == 1)
            if (auto const count = ::read(STDIN_FILENO, chunk.data(), chunk.size()); count > 0)
                given.assign(chunk.data(), static_cast<std::size_t>(count));
        return 0;
    });
    CHECK(line == "ask~");
    CHECK(isCanonical);
    CHECK(given == "secret\n");
}

TEST_CASE("TerminalInput.posix.no_query_behind_waiting_input", "[tui]")
{
    // The reply would come behind the waiting line, and a reader of lines would leave it there.
    auto const writtenWith = [](TypedAhead typedAhead, std::string_view keys) {
        auto const terminal = TypedTerminal {};
        if (!keys.empty())
            terminal.type(keys, "\r\n");
        return onTerminal(terminal, typedAhead, [&](TerminalInput& input) {
            auto const isInitialized = input.initialize().has_value();
            return isInitialized ? terminal.written() : std::string { "(not initialized)" };
        });
    };
    using core::tui::protocols::QueryColorScheme;
    CHECK(writtenWith(TypedAhead::Kept, "").contains(QueryColorScheme));
    CHECK_FALSE(writtenWith(TypedAhead::Kept, "ls\r").contains(QueryColorScheme));
    CHECK(writtenWith(TypedAhead::Dropped, "ls\r").contains(QueryColorScheme));
}

TEST_CASE("TerminalInput.posix.enter_arrives_as_a_byte_if_typed_ahead_input_is_kept", "[tui]")
{
    // What waits can be read by a program that knows nothing of escape codes for plain keys.
    auto const enabledWith = [](TypedAhead typedAhead) {
        auto const terminal = TypedTerminal {};
        return onTerminal(terminal, typedAhead, [&](TerminalInput& input) {
            auto const isInitialized = input.initialize().has_value();
            return isInitialized ? terminal.written() : std::string { "(not initialized)" };
        });
    };
    CHECK(enabledWith(TypedAhead::Kept).contains("\033[>5u"));
    CHECK_FALSE(enabledWith(TypedAhead::Kept).contains("\033[>13u"));
    CHECK(enabledWith(TypedAhead::Dropped).contains("\033[>13u"));
}
