// SPDX-License-Identifier: Apache-2.0
// core::platform::UniqueFd over real descriptors, and BasicUniqueFd over a recording closer for what a
// real close() cannot be made to do on demand: fail, and fail with EINTR.

#include <core/platform/UniqueFd.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cerrno>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

using core::platform::BasicUniqueFd;
using core::platform::PosixFdCloser;
using core::platform::UniqueFd;

namespace
{

static_assert(std::is_same_v<UniqueFd, BasicUniqueFd<PosixFdCloser>>);
static_assert(!std::is_copy_constructible_v<UniqueFd>);
static_assert(!std::is_copy_assignable_v<UniqueFd>);
static_assert(std::is_nothrow_move_constructible_v<UniqueFd>);
static_assert(std::is_nothrow_move_assignable_v<UniqueFd>);
static_assert(std::is_nothrow_destructible_v<UniqueFd>);
static_assert(std::is_nothrow_default_constructible_v<UniqueFd>);
static_assert(std::is_nothrow_constructible_v<UniqueFd, int>);
static_assert(!std::is_convertible_v<int, UniqueFd>, "the constructor from int is explicit");
static_assert(noexcept(std::declval<UniqueFd&>().reset()));
static_assert(noexcept(std::declval<UniqueFd&>().reset(0)));
static_assert(noexcept(std::declval<UniqueFd&>().release()));
static_assert(noexcept(std::declval<UniqueFd&>().close()));
static_assert(noexcept(std::declval<UniqueFd const&>().get()));
static_assert(noexcept(std::declval<UniqueFd const&>().isOpen()));
static_assert(sizeof(UniqueFd) == sizeof(int), "the default closer takes no space");

/// @return True if @p fd names no open descriptor of this process.
[[nodiscard]] bool isClosed(int fd)
{
    errno = 0;
    return ::fcntl(fd, F_GETFD) == -1 && errno == EBADF;
}

/// Both ends of a fresh pipe, each owned.
struct OwnedPipe
{
    UniqueFd read;
    UniqueFd write;
};

[[nodiscard]] OwnedPipe makePipe()
{
    auto fds = std::array<int, 2> { -1, -1 };
    REQUIRE(::pipe(fds.data()) == 0);
    return OwnedPipe { .read = UniqueFd { fds[0] }, .write = UniqueFd { fds[1] } };
}

/// What a RecordingCloser was asked to do: the descriptors it closed, in order.
struct CloseLog
{
    std::vector<int> closed;
    int failWith = 0; ///< The errno every close reports; 0 to succeed.
};

/// A closer that closes nothing, records each call in a CloseLog, and fails as that log says, with
/// close(2)'s convention of -1 and errno.
class RecordingCloser
{
  public:
    explicit RecordingCloser(CloseLog& log) noexcept: _log { &log } {}

    int operator()(int fd) noexcept
    {
        _log->closed.push_back(fd);
        if (_log->failWith == 0)
            return 0;
        errno = _log->failWith;
        return -1;
    }

  private:
    CloseLog* _log;
};

using RecordedFd = BasicUniqueFd<RecordingCloser>;

/// Moves out of @p from, which a case then inspects: what a moved-from object promises. Through a
/// function, so that reading the source afterwards is not a local's use after move.
template <typename T>
T moveOutOf(T& from)
{
    return std::move(from);
}

/// Move-assigns @p from to @p to, which may be the same object.
template <typename T>
void moveAssign(T& to, T& from)
{
    to = std::move(from);
}

static_assert(sizeof(RecordedFd) > sizeof(int), "a closer with state is stored");

} // namespace

TEST_CASE("UniqueFd.default-constructed owns no descriptor", "[platform][UniqueFd]")
{
    auto const fd = UniqueFd {};
    CHECK(fd.get() == -1);
    CHECK_FALSE(fd.isOpen());
}

TEST_CASE("UniqueFd.constructed from -1 owns no descriptor", "[platform][UniqueFd]")
{
    auto const fd = UniqueFd { -1 };
    CHECK(fd.get() == -1);
    CHECK_FALSE(fd.isOpen());
}

TEST_CASE("UniqueFd.any negative value is no descriptor, and reads back as -1", "[platform][UniqueFd]")
{
    auto log = CloseLog {};
    {
        auto const fd = RecordedFd { -7, RecordingCloser { log } };
        CHECK(fd.get() == -1);
        CHECK_FALSE(fd.isOpen());
    }
    CHECK(log.closed.empty());
}

TEST_CASE("UniqueFd.owns a real descriptor and closes it when destroyed", "[platform][UniqueFd]")
{
    auto raw = -1;
    {
        auto [read, write] = makePipe();
        raw = read.get();
        CHECK(read.isOpen());
        CHECK_FALSE(isClosed(raw));
    }
    CHECK(isClosed(raw));
}

TEST_CASE("UniqueFd.a move constructor transfers the descriptor and leaves the source none",
          "[platform][UniqueFd]")
{
    auto pipe = makePipe();
    auto const raw = pipe.read.get();
    {
        auto const moved = moveOutOf(pipe.read);
        CHECK(moved.get() == raw);
        CHECK(pipe.read.get() == -1);
        CHECK_FALSE(pipe.read.isOpen());
        CHECK_FALSE(isClosed(raw));
    }
    CHECK(isClosed(raw));
}

TEST_CASE("UniqueFd.move assignment closes the previous descriptor and takes the other's",
          "[platform][UniqueFd]")
{
    auto first = makePipe();
    auto second = makePipe();
    auto const previous = first.read.get();
    auto const taken = second.read.get();

    moveAssign(first.read, second.read);

    CHECK(isClosed(previous));
    CHECK(first.read.get() == taken);
    CHECK(second.read.get() == -1);
    CHECK_FALSE(isClosed(taken));
}

TEST_CASE("UniqueFd.move assignment to itself keeps the descriptor open", "[platform][UniqueFd]")
{
    auto pipe = makePipe();
    auto const raw = pipe.read.get();
    moveAssign(pipe.read, pipe.read);

    CHECK(pipe.read.get() == raw);
    CHECK_FALSE(isClosed(raw));
}

TEST_CASE("UniqueFd.release hands the descriptor over without closing it", "[platform][UniqueFd]")
{
    auto pipe = makePipe();
    auto const raw = pipe.read.get();

    auto const released = pipe.read.release();

    CHECK(released == raw);
    CHECK(pipe.read.get() == -1);
    CHECK_FALSE(pipe.read.isOpen());
    CHECK_FALSE(isClosed(raw));
    CHECK(::close(released) == 0);
}

TEST_CASE("UniqueFd.reset with no argument closes the descriptor", "[platform][UniqueFd]")
{
    auto pipe = makePipe();
    auto const raw = pipe.read.get();

    pipe.read.reset();

    CHECK(pipe.read.get() == -1);
    CHECK(isClosed(raw));
}

TEST_CASE("UniqueFd.reset to another descriptor closes the old one and owns the new one",
          "[platform][UniqueFd]")
{
    auto pipe = makePipe();
    auto const old = pipe.read.get();
    auto const replacement = pipe.write.release();

    pipe.read.reset(replacement);

    CHECK(isClosed(old));
    CHECK(pipe.read.get() == replacement);
    CHECK_FALSE(isClosed(replacement));
}

TEST_CASE("UniqueFd.reset to the descriptor it already owns keeps it open", "[platform][UniqueFd]")
{
    auto pipe = makePipe();
    auto const raw = pipe.read.get();

    pipe.read.reset(raw);

    CHECK(pipe.read.get() == raw);
    CHECK_FALSE(isClosed(raw));
}

TEST_CASE("UniqueFd.close closes the descriptor and reports success", "[platform][UniqueFd]")
{
    auto pipe = makePipe();
    auto const raw = pipe.read.get();

    auto const closed = pipe.read.close();

    CHECK(closed.has_value());
    CHECK(pipe.read.get() == -1);
    CHECK(isClosed(raw));
}

TEST_CASE("UniqueFd.close of no descriptor calls no closer and succeeds", "[platform][UniqueFd]")
{
    auto log = CloseLog {};
    auto fd = RecordedFd { -1, RecordingCloser { log } };

    auto const closed = fd.close();

    CHECK(closed.has_value());
    CHECK(log.closed.empty());
}

TEST_CASE("UniqueFd.an interrupted close is reported once and never retried", "[platform][UniqueFd]")
{
    auto log = CloseLog { .closed = {}, .failWith = EINTR };
    {
        auto fd = RecordedFd { 42, RecordingCloser { log } };

        auto const closed = fd.close();

        REQUIRE_FALSE(closed.has_value());
        CHECK(closed.error() == std::errc::interrupted);
        CHECK(fd.get() == -1);
        CHECK_FALSE(fd.isOpen());
        CHECK(log.closed == std::vector { 42 });
    }
    // The destructor finds nothing left to close.
    CHECK(log.closed == std::vector { 42 });
}

TEST_CASE("UniqueFd.a close error other than EINTR carries its errno", "[platform][UniqueFd]")
{
    auto log = CloseLog { .closed = {}, .failWith = EIO };
    auto fd = RecordedFd { 7, RecordingCloser { log } };

    auto const closed = fd.close();

    REQUIRE_FALSE(closed.has_value());
    CHECK(closed.error() == std::errc::io_error);
    CHECK(log.closed == std::vector { 7 });
}

TEST_CASE("UniqueFd.the destructor closes once, even when interrupted", "[platform][UniqueFd]")
{
    auto log = CloseLog { .closed = {}, .failWith = EINTR };
    {
        auto const fd = RecordedFd { 5, RecordingCloser { log } };
    }
    CHECK(log.closed == std::vector { 5 });
}

TEST_CASE("UniqueFd.reset closes once, even when interrupted, and owns the new descriptor",
          "[platform][UniqueFd]")
{
    auto log = CloseLog { .closed = {}, .failWith = EINTR };
    auto fd = RecordedFd { 5, RecordingCloser { log } };

    fd.reset(6);

    CHECK(log.closed == std::vector { 5 });
    CHECK(fd.get() == 6);
}

TEST_CASE("UniqueFd.reset to the same descriptor calls no closer", "[platform][UniqueFd]")
{
    auto log = CloseLog {};
    auto fd = RecordedFd { 5, RecordingCloser { log } };

    fd.reset(5);

    CHECK(log.closed.empty());
    CHECK(fd.get() == 5);
}

TEST_CASE("UniqueFd.move assignment closes the previous descriptor with its own closer",
          "[platform][UniqueFd]")
{
    auto firstLog = CloseLog {};
    auto secondLog = CloseLog {};
    auto first = RecordedFd { 3, RecordingCloser { firstLog } };
    auto second = RecordedFd { 4, RecordingCloser { secondLog } };

    moveAssign(first, second);

    CHECK(firstLog.closed == std::vector { 3 });
    CHECK(secondLog.closed.empty());

    first.reset();
    CHECK(secondLog.closed == std::vector { 4 }); // the closer travelled with the descriptor
}
