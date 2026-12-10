// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// How deep an accept queue a listener asks for, spelled the way each platform's `::listen` reads
/// it: the rows of @c ListenBacklogSpellings and the pure @c listenArgumentForDepth over them.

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
/// @c ListenBacklogSpellings is testable on every host. Production asks
/// `detail::nativeListenBacklogDialect()`, which each platform's sources define once.
enum class ListenBacklogDialect : std::uint8_t
{
    /// The argument is the queue length. The kernel lowers it to its own ceiling without a word:
    /// `net.core.somaxconn` on Linux (4096 by default since Linux 5.4), `kern.ipc.somaxconn` on
    /// macOS and FreeBSD (128 by default on macOS).
    Posix,

    /// Winsock. A positive argument is a plain length that the provider may treat as it likes,
    /// which is what overflowed in fastcached's measurement (core-cpp#74); a negative one is
    /// `SOMAXCONN_HINT(n)`, which winsock2.h defines as `-(n)`, and which Windows clamps to
    /// [200, 65535].
    Windows,
};

/// How one dialect encodes a depth once it is bounded.
enum class BacklogEncoding : std::uint8_t
{
    AsIs,    ///< The depth itself.
    Negated, ///< The depth's negation: `SOMAXCONN_HINT(n)` is `-(n)`.
};

/// One dialect's spelling of an accept-queue depth.
struct ListenBacklogSpelling
{
    ListenBacklogDialect dialect; ///< The dialect this row spells for.
    int fewest;                   ///< The platform's lowest depth; a smaller request, zero or a
                                  ///< negative one included, is raised to it.
    int most;                     ///< A larger request is lowered to this.
    BacklogEncoding encoding;     ///< How the depth, once bounded, becomes the argument.
};

/// Every dialect's spelling, in enumerator order.
///
/// **A depth is a request, not a promise**, in the same register as @c SocketBufferSizes: the
/// kernel bounds it too (see each @c ListenBacklogDialect). The rows say what each platform does
/// at the bottom and keep the argument meaningful at the top:
///
/// - **POSIX**: one at the least -- a queue asked to be empty is a mistake each kernel answers
///   differently, not a request -- and anything an `int` holds above it, which the kernel lowers
///   to its `somaxconn`.
/// - **Windows**: 200 to 65535, the range Windows clamps `SOMAXCONN_HINT` to, so the row states
///   the depth Windows actually gives rather than one it would silently raise.
inline constexpr auto ListenBacklogSpellings = std::array<ListenBacklogSpelling, 2> { {
    { .dialect = ListenBacklogDialect::Posix,
      .fewest = 1,
      .most = std::numeric_limits<int>::max(),
      .encoding = BacklogEncoding::AsIs },
    { .dialect = ListenBacklogDialect::Windows,
      .fewest = 200,
      .most = 65535,
      .encoding = BacklogEncoding::Negated },
} };

static_assert(
    [] {
        for (auto const index: std::views::iota(std::size_t { 0 }, ListenBacklogSpellings.size()))
        {
            auto const& row = ListenBacklogSpellings.at(index);
            if (static_cast<std::size_t>(row.dialect) != index || row.fewest <= 0 || row.fewest > row.most)
                return false;
        }
        return true;
    }(),
    "one row per ListenBacklogDialect, in enumerator order, each a positive range");

/// The `::listen` argument that asks @p dialect for an accept queue @p depth connections deep.
/// @param depth How many completed connections the queue should hold before anyone accepts. An
///        `int`, as a configured depth usually is; zero or less asks for the platform's lowest.
/// @param dialect How the platform's `::listen` reads its argument.
/// @return @p depth, bounded to the dialect's row and encoded as it says.
[[nodiscard]] constexpr int listenArgumentForDepth(int depth, ListenBacklogDialect dialect) noexcept
{
    auto const& row = ListenBacklogSpellings.at(static_cast<std::size_t>(dialect));
    auto const bounded = std::clamp(depth, row.fewest, row.most);
    switch (row.encoding)
    {
        case BacklogEncoding::AsIs: return bounded;
        case BacklogEncoding::Negated: return -bounded;
    }
    return bounded;
}

} // namespace core::net
