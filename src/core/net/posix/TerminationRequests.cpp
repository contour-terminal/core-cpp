// SPDX-License-Identifier: Apache-2.0
//
// Termination requests on POSIX: a `sigaction` handler for SIGINT and SIGTERM writes one byte per
// request into a self-pipe, and the loop watches its read end.
//
// The handler does three async-signal-safe things and nothing more: an atomic increment, a
// `write(2)`, an atomic decrement, with `errno` saved around them. It runs on whichever thread the
// kernel picked, which is the point -- a signalfd sees a signal only while EVERY thread blocks it,
// so a thread created before the mask was set would take the default action and end the process.
#include <core/net/TerminationRequests.hpp>

#include <core/Utils.hpp>
#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/posix/FdUtils.hpp>
#include <core/platform/SignalClaim.hpp>
#include <core/platform/UniqueFd.hpp>

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <thread>
#include <utility>

#include <unistd.h>

namespace core::net
{

namespace
{
    /// One signal the factory takes, and the request it is.
    struct SignalRow
    {
        int signal;
        TerminationRequest request;
    };

    /// The signals termination requests own. A new one is a row here.
    constexpr auto SignalRows = std::array {
        SignalRow { .signal = SIGINT, .request = TerminationRequest::Interrupt },
        SignalRow { .signal = SIGTERM, .request = TerminationRequest::Terminate },
    };

    /// The dispositions the factory replaced, one per row of @c SignalRows.
    using Dispositions = std::array<struct sigaction, SignalRows.size()>;

    /// @return The signal numbers of @c SignalRows, as @c platform::SignalClaim takes them.
    [[nodiscard]] constexpr std::array<int, SignalRows.size()> claimedSignals() noexcept
    {
        auto signals = std::array<int, SignalRows.size()> {};
        for (auto const [index, row]: core::views::enumerate(SignalRows))
            signals.at(index) = row.signal;
        return signals;
    }

    /// The write end of the live object's pipe, or -1. Process-wide because a signal handler can
    /// reach nothing else; at most one object is alive, which its SignalClaim guarantees.
    std::atomic<int> requestWriteFd { -1 };

    /// Handlers between reading @c requestWriteFd and finishing their write. The destructor waits for
    /// zero after clearing the descriptor, so no handler writes into a descriptor it closed.
    std::atomic<int> handlersInFlight { 0 };

    static_assert(std::atomic<int>::is_always_lock_free, "a signal handler may only touch lock-free atomics");

    /// What a byte that names no request reads as; never written by a row.
    constexpr auto NoRequest = std::byte { 0xFF };

    /// @return The byte that carries @p signal's request through the pipe; @c NoRequest for none.
    [[nodiscard]] std::byte requestByte(int signal) noexcept
    {
        for (auto const& row: SignalRows)
            if (row.signal == signal)
                return static_cast<std::byte>(row.request);
        return NoRequest;
    }

    extern "C" void onTerminationSignal(int signal)
    {
        auto const savedErrno = errno;
        handlersInFlight.fetch_add(1);
        if (auto const fd = requestWriteFd.load(); fd >= 0)
        {
            auto const byte = requestByte(signal);
            // A full pipe drops this request; thousands are already queued ahead of it.
            auto const written = ::write(fd, &byte, 1);
            static_cast<void>(written);
        }
        handlersInFlight.fetch_sub(1);
        errno = savedErrno;
    }

    /// Puts back the dispositions of the first @p count rows of @c SignalRows, last installed first,
    /// so a teardown unwinds the setup as a stack does.
    void restoreDispositions(Dispositions const& previous, std::size_t count) noexcept
    {
        for (auto const index: std::views::iota(std::size_t { 0 }, count) | std::views::reverse)
            ::sigaction(SignalRows.at(index).signal, &previous.at(index), nullptr);
    }

    /// The live object: the claim, the pipe and the dispositions it replaced.
    class PosixTerminationRequests final: public ITerminationRequests
    {
      public:
        PosixTerminationRequests(EventLoop& loop,
                                 platform::SignalClaim claim,
                                 platform::UniqueFd readEnd,
                                 platform::UniqueFd writeEnd,
                                 Dispositions const& previous) noexcept:
            _loop { &loop },
            _claim { std::move(claim) },
            _readEnd { std::move(readEnd) },
            _writeEnd { std::move(writeEnd) },
            _previous { previous }
        {
        }

        PosixTerminationRequests(PosixTerminationRequests const&) = delete;
        PosixTerminationRequests& operator=(PosixTerminationRequests const&) = delete;
        PosixTerminationRequests(PosixTerminationRequests&&) = delete;
        PosixTerminationRequests& operator=(PosixTerminationRequests&&) = delete;

        ~PosixTerminationRequests() override
        {
            restoreDispositions(_previous, SignalRows.size());
            // A handler that started before the dispositions went back may still be writing.
            requestWriteFd.store(-1);
            while (handlersInFlight.load() != 0)
                std::this_thread::yield();
            // A parked wait unwinds by OperationCancelled, without re-entering a member.
            _loop->notifyHandleClosing(_readEnd.get(), FdWakePolicy::Cancel);
        }

        async::Task<std::expected<TerminationRequest, NetError>> waitForRequest() override
        {
            while (true)
            {
                auto byte = std::byte {};
                auto const got = ::read(_readEnd.get(), &byte, 1);
                if (got == 1)
                {
                    for (auto const& row: SignalRows)
                        if (static_cast<std::byte>(row.request) == byte)
                            co_return row.request;
                    continue;
                }
                if (got < 0 && errno == EINTR)
                    continue;
                if (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
                    co_return std::unexpected(makeNetError(
                        NetErrorCode::SystemError, errno, "reading the termination-request pipe"));
                try
                {
                    co_await _loop->waitReadable(_readEnd.get());
                }
                catch (FdRegistrationFailed const& failure)
                {
                    co_return std::unexpected(failure.reason);
                }
            }
        }

        /// Nothing waits for it here: a signal handler has already returned, and the process lives on.
        void acknowledge() noexcept override {}

      private:
        EventLoop* _loop;             ///< Where waits park.
        platform::SignalClaim _claim; ///< SIGINT and SIGTERM, held.
        platform::UniqueFd _readEnd;  ///< What the loop watches.
        platform::UniqueFd _writeEnd; ///< What the handler writes.
        Dispositions _previous;       ///< What destruction restores.
    };

    /// @return A non-blocking, close-on-exec pipe (read end, write end); empty if the system refused.
    [[nodiscard]] std::optional<std::pair<platform::UniqueFd, platform::UniqueFd>> makePipe() noexcept
    {
        auto fds = std::array<int, 2> { -1, -1 };
        if (::pipe(fds.data()) != 0)
            return std::nullopt;
        auto readEnd = platform::UniqueFd { fds[0] };
        auto writeEnd = platform::UniqueFd { fds[1] };
        if (!makeNonBlockingCloexec(readEnd.get()) || !makeNonBlockingCloexec(writeEnd.get()))
            return std::nullopt;
        return std::pair { std::move(readEnd), std::move(writeEnd) };
    }
} // namespace

std::expected<std::unique_ptr<ITerminationRequests>, TerminationSetupError> makeTerminationRequests(
    EventLoop& loop)
{
    static constexpr auto Claimed = claimedSignals();
    auto claim = platform::SignalClaim::acquire(Claimed);
    if (!claim)
        return std::unexpected(TerminationSetupError::AlreadyHandled);
    auto pipe = makePipe();
    if (!pipe)
        return std::unexpected(TerminationSetupError::SystemError);

    requestWriteFd.store(pipe->second.get());
    struct sigaction handler {};
    handler.sa_handler = &onTerminationSignal;
    handler.sa_flags = SA_RESTART;
    sigemptyset(&handler.sa_mask);
    auto previous = Dispositions {};
    for (auto const [index, row]: core::views::enumerate(SignalRows))
    {
        if (::sigaction(row.signal, &handler, &previous.at(index)) == 0)
            continue;
        restoreDispositions(previous, index);
        requestWriteFd.store(-1);
        return std::unexpected(TerminationSetupError::SystemError);
    }
    return std::make_unique<PosixTerminationRequests>(
        loop, std::move(*claim), std::move(pipe->first), std::move(pipe->second), previous);
}

} // namespace core::net
