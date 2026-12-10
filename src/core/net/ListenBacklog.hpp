// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// `ListenBacklog` -- how deep a listener's accept queue is asked to be, spelled per platform.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ranges>

namespace core::net
{

/// How a platform's `::listen` reads its backlog argument.
///
/// A parameter of the mapping rather than a fact the mapping looks up, so that every row of
/// @c ListenBacklogSpellings is testable on every host: each platform's listener names its own
/// dialect where it calls `::listen` (`posix/SocketsPosix.cpp`, `windows/SocketsWin32.cpp`).
enum class ListenBacklogDialect : std::uint8_t
{
    /// The argument is the queue length. The kernel lowers it to its own ceiling without a word:
    /// `net.core.somaxconn` on Linux (4096 by default since Linux 5.4), `kern.ipc.somaxconn` on
    /// macOS and FreeBSD (128 by default on macOS).
    Posix,

    /// Winsock. A positive argument is taken as a plain length that the provider may treat as it
    /// likes, which is what overflowed in fastcached's measurement; a negative one is
    /// `SOMAXCONN_HINT(n)`, which is `-(n)`, and Windows clamps the `n` of it to [200, 65535].
    Windows,
};

/// How one dialect spells a requested depth.
enum class BacklogEncoding : std::uint8_t
{
    AsIs,    ///< The depth itself.
    Negated, ///< The depth's negation: `SOMAXCONN_HINT(n)` is `-(n)`.
};

/// One dialect's spelling of an accept-queue depth.
struct ListenBacklogSpelling
{
    ListenBacklogDialect dialect; ///< The dialect this row spells for.
    std::uint32_t fewest;         ///< A smaller depth is raised to this.
    std::uint32_t most;           ///< A larger depth is lowered to this; it fits the argument's `int`.
    BacklogEncoding encoding;     ///< How the depth, once bounded, becomes the argument.
};

/// Every dialect's spelling, in enumerator order.
///
/// **A depth is a request, not a promise**, in the same register as @c SocketBufferSizes: the
/// kernel raises and lowers it in turn (see each @c ListenBacklogDialect), so the table only keeps
/// the argument meaningful -- inside an `int`, and never zero, whose meaning each kernel decides for
/// itself (Linux still queues one connection). A depth of zero is therefore raised to one rather
/// than refused: no other part of `listen()` refuses a backlog, and a queue asked to be empty is
/// a mistake the platforms answer differently, not a request. Windows' `most` is the hint's own
/// ceiling: Windows would lower a deeper request to it anyway, and stopping there keeps the
/// argument exactly what `SOMAXCONN_HINT` spells.
inline constexpr auto ListenBacklogSpellings = std::array<ListenBacklogSpelling, 2> { {
    { .dialect = ListenBacklogDialect::Posix,
      .fewest = 1,
      .most = static_cast<std::uint32_t>(std::numeric_limits<int>::max()),
      .encoding = BacklogEncoding::AsIs },
    { .dialect = ListenBacklogDialect::Windows,
      .fewest = 1,
      .most = 65535,
      .encoding = BacklogEncoding::Negated },
} };

static_assert(
    [] {
        for (auto const index: std::views::iota(std::size_t { 0 }, ListenBacklogSpellings.size()))
        {
            auto const& row = ListenBacklogSpellings.at(index);
            if (static_cast<std::size_t>(row.dialect) != index || row.fewest == 0 || row.fewest > row.most
                || row.most > static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
                return false;
        }
        return true;
    }(),
    "one row per ListenBacklogDialect, in enumerator order, each bounded inside a positive int");

/// The `::listen` argument that asks @p dialect for an accept queue @p depth connections deep.
/// @param depth The number of completed connections the queue should hold before anyone accepts.
/// @param dialect How the platform's `::listen` reads its argument.
/// @return @p depth, bounded to the dialect's row and encoded as it says.
[[nodiscard]] constexpr int listenArgumentForDepth(std::uint32_t depth, ListenBacklogDialect dialect) noexcept
{
    auto const& row = ListenBacklogSpellings.at(static_cast<std::size_t>(dialect));
    auto const bounded = static_cast<int>(std::clamp(depth, row.fewest, row.most));
    switch (row.encoding)
    {
        case BacklogEncoding::AsIs: return bounded;
        case BacklogEncoding::Negated: return -bounded;
    }
    return bounded;
}

/// The backlog a listener is created with: a depth, spelled per platform, or an argument passed
/// to `::listen` as it is.
///
/// **Ask for a depth** -- @c ListenBacklog::depth -- to have a deep queue on every platform: the
/// plain value on POSIX, `SOMAXCONN_HINT(n)` on Windows. A plain 128 on Windows overflowed in
/// fastcached under a 300-connect loopback burst (the slowest connect took 1,036 ms, its SYN
/// retransmitted), and `SOMAXCONN` still overflowed between 100 and 300; `SOMAXCONN_HINT(4096)`
/// held 600 at once under 25 ms (core-cpp#74).
///
/// **An `int` is passed as it is**, on every platform, which is what `ListenOptions::backlog` did
/// when it was an `int`: a caller that spells `SOMAXCONN_HINT` itself (`-4096` on Windows) keeps
/// what it had, and gets the same argument from `ListenBacklog::depth(4096)`.
class ListenBacklog
{
  public:
    /// An argument passed to `::listen` as it is, on every platform.
    ///
    /// **Implicit, deliberately**: it is what keeps `ListenOptions { .backlog = 1 }` and
    /// `listen(loop, host, port, 64)` compiling, with the meaning they had when the field and the
    /// parameter were an `int`. It converts from nothing an `int` did not already accept.
    /// @param argument The `::listen` argument.
    constexpr ListenBacklog(int argument) noexcept: _form { Form::Verbatim }, _value { argument } {}

    /// @param argument The `::listen` argument, passed as it is on every platform.
    /// @return A backlog that is that argument.
    [[nodiscard]] static constexpr ListenBacklog verbatim(int argument) noexcept
    {
        return ListenBacklog { argument };
    }

    /// @param connections How many completed connections the queue should hold before anyone
    ///        accepts; bounded as @c ListenBacklogSpellings says.
    /// @return A backlog each platform's listener spells for itself.
    [[nodiscard]] static constexpr ListenBacklog depth(std::uint32_t connections) noexcept
    {
        return ListenBacklog { Form::Depth, connections };
    }

    /// @param dialect How the platform's `::listen` reads its argument.
    /// @return The argument to pass it.
    [[nodiscard]] constexpr int argumentFor(ListenBacklogDialect dialect) const noexcept
    {
        switch (_form)
        {
            case Form::Verbatim: return static_cast<int>(_value);
            case Form::Depth: return listenArgumentForDepth(static_cast<std::uint32_t>(_value), dialect);
        }
        return static_cast<int>(_value);
    }

    [[nodiscard]] constexpr bool operator==(ListenBacklog const&) const noexcept = default;

  private:
    /// Which of the two a backlog is.
    enum class Form : std::uint8_t
    {
        Verbatim, ///< `_value` is the argument.
        Depth,    ///< `_value` is a depth, spelled by @c listenArgumentForDepth.
    };

    constexpr ListenBacklog(Form form, std::uint32_t depth) noexcept: _form { form }, _value { depth } {}

    Form _form;
    std::int64_t _value; ///< An `int` argument or a `std::uint32_t` depth, which both fit.
};

} // namespace core::net
