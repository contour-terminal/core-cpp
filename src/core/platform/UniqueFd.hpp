// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file UniqueFd.hpp
/// @brief The sole owner of one POSIX file descriptor, closed once and without throwing.
///
/// POSIX only: Windows has no file descriptors to own, so a Windows build does not publish this
/// header, and refuses to compile it should it be included regardless.
///
/// **Why a close is never retried.** A `close(2)` that fails with `EINTR` leaves the descriptor in
/// a state POSIX.1-2017 calls unspecified, and the systems core-cpp runs on resolve it as "closed":
/// Linux frees the descriptor before it can be interrupted (its `close(2)` says a retry "is a bad
/// idea"), and FreeBSD frees it on every error but `EBADF`. macOS's `close(2)` lists `EINTR` and says
/// nothing about the descriptor afterwards. Only HP-UX documents the opposite. So a retry does not
/// close the descriptor a second time; it closes whatever number the kernel handed out in between,
/// which, in a process with more than one thread, can be a descriptor another thread has just
/// opened. Leaking a descriptor on the one system that keeps it open is the lesser harm, and the
/// one this type chooses: every close here is exactly one call, and the descriptor is no longer
/// owned afterwards, whatever the call returned.

#ifdef _WIN32
    #error "core::platform::UniqueFd owns a POSIX file descriptor; Windows has none"
#endif

#include <cerrno>
#include <expected>
#include <system_error>
#include <type_traits>
#include <utility>

#include <unistd.h>

namespace core::platform
{

/// What @c BasicUniqueFd closes a descriptor with: an object called with the descriptor that
/// follows `close(2)`'s convention, returning 0 on success and -1 with `errno` set on failure,
/// without throwing.
template <typename T>
concept FdCloser = std::is_nothrow_invocable_r_v<int, T&, int> && std::is_nothrow_move_constructible_v<T>
                   && std::is_nothrow_move_assignable_v<T>;

/// The closer @c UniqueFd uses: the `close(2)` system call, called once.
struct PosixFdCloser
{
    /// Closes @p fd.
    /// @param fd An open descriptor.
    /// @return `close(2)`'s result: 0, or -1 with `errno` set.
    int operator()(int fd) const noexcept { return ::close(fd); }
};

/// A move-only owner of one file descriptor, which it closes exactly once: in @c close(), in
/// @c reset(), or when it is destroyed. -1 means "no descriptor", and so does every other negative
/// value it is given.
///
/// Nothing in it throws. A close that fails is reported by @c close(), which hands back the
/// `errno`, and is ignored by the destructor and @c reset(), which have nobody to report to. A
/// close is never retried, on `EINTR` or otherwise; see the file documentation for why.
///
/// @tparam Closer What closes the descriptor; @c PosixFdCloser in production. The seam exists so
///         that a test can observe and fail the close, which a real descriptor cannot be made to do
///         on demand, and so that an owner which must route its closes elsewhere can say so. A
///         stateless closer takes no space, so a @c UniqueFd is the size of an `int`. A closer
///         travels with its descriptor when the owner is moved.
template <FdCloser Closer>
class BasicUniqueFd
{
  public:
    /// The value of @c get() when no descriptor is owned.
    static constexpr int NoDescriptor = -1;

    /// Owns no descriptor.
    BasicUniqueFd() noexcept
        requires std::is_nothrow_default_constructible_v<Closer>
    = default;

    /// Takes ownership of @p fd.
    /// @param fd The descriptor to own; a negative value owns none.
    explicit BasicUniqueFd(int fd) noexcept
        requires std::is_nothrow_default_constructible_v<Closer>
        : _fd { fd < 0 ? NoDescriptor : fd }
    {
    }

    /// Takes ownership of @p fd, to be closed by @p closer.
    /// @param fd The descriptor to own; a negative value owns none.
    /// @param closer What closes it.
    BasicUniqueFd(int fd, Closer closer) noexcept:
        _fd { fd < 0 ? NoDescriptor : fd }, _closer { std::move(closer) }
    {
    }

    BasicUniqueFd(BasicUniqueFd const&) = delete;
    BasicUniqueFd& operator=(BasicUniqueFd const&) = delete;

    /// Takes @p other's descriptor and closer, leaving @p other owning none.
    /// @param other The owner to move from.
    BasicUniqueFd(BasicUniqueFd&& other) noexcept:
        _fd { std::exchange(other._fd, NoDescriptor) }, _closer { std::move(other._closer) }
    {
    }

    /// Closes the descriptor this owns, then takes @p other's descriptor and closer, leaving
    /// @p other owning none. Assigning an owner to itself changes nothing.
    /// @param other The owner to move from.
    /// @return This owner.
    BasicUniqueFd& operator=(BasicUniqueFd&& other) noexcept
    {
        if (this != &other)
        {
            closeOwned();
            _fd = std::exchange(other._fd, NoDescriptor);
            _closer = std::move(other._closer);
        }
        return *this;
    }

    /// Closes the descriptor, if one is owned, and ignores the result.
    ~BasicUniqueFd() { closeOwned(); }

    /// @return The descriptor, borrowed for as long as this owns it; -1 if none is owned.
    [[nodiscard]] int get() const noexcept { return _fd; }

    /// @return True if a descriptor is owned.
    [[nodiscard]] bool isOpen() const noexcept { return _fd != NoDescriptor; }

    /// Closes the descriptor, if one is owned, ignoring the result, and owns none.
    void reset() noexcept { closeOwned(); }

    /// Closes the descriptor this owns, ignoring the result, and owns @p fd instead.
    ///
    /// Resetting to the descriptor already owned changes nothing: closing it first would leave
    /// this owning a number that names no descriptor, or a stranger's.
    /// @param fd The descriptor to own; a negative value owns none.
    void reset(int fd) noexcept
    {
        auto const replacement = fd < 0 ? NoDescriptor : fd;
        if (replacement == _fd)
            return;
        closeOwned();
        _fd = replacement;
    }

    /// Gives the descriptor up without closing it.
    /// @return The descriptor, now the caller's to close; -1 if none was owned.
    [[nodiscard]] int release() noexcept { return std::exchange(_fd, NoDescriptor); }

    /// Closes the descriptor once, and owns none afterwards, whether or not the close succeeded.
    /// @return Nothing on success, and when no descriptor was owned. Otherwise the `errno` the
    ///         close reported, in @c std::generic_category(); `EINTR` included, which is not
    ///         retried: the descriptor is no longer this owner's either way.
    [[nodiscard]] std::expected<void, std::error_code> close() noexcept
    {
        if (_fd == NoDescriptor)
            return {};
        if (_closer(std::exchange(_fd, NoDescriptor)) == 0)
            return {};
        return std::unexpected(std::error_code { errno, std::generic_category() });
    }

  private:
    /// Closes the descriptor, if one is owned, and ignores the result: what the destructor, @c reset()
    /// and a move assignment do, none of which has anybody to report a failure to.
    void closeOwned() noexcept
    {
        if (_fd != NoDescriptor)
            static_cast<void>(_closer(std::exchange(_fd, NoDescriptor)));
    }

    int _fd = NoDescriptor;
    [[no_unique_address]] Closer _closer {};
};

/// The owner of one POSIX file descriptor, closed by `close(2)`.
using UniqueFd = BasicUniqueFd<PosixFdCloser>;

} // namespace core::platform
