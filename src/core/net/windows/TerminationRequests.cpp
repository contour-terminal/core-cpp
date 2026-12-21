// SPDX-License-Identifier: Apache-2.0
//
// Termination requests on Windows: a console control handler records the request and wakes the loop
// through a platform::Wakeup, whose event the loop waits on as a waitable handle.
//
// The system runs a console control handler on a thread of its own, so the queue it appends to is
// guarded by a mutex rather than kept in lock-free atomics: unlike a POSIX signal handler, that
// thread may take a lock -- and may block, which a close needs: the system ends the process when the
// handler of a close returns, so that handler waits for the owner's acknowledge(), bounded.
#include <core/net/TerminationRequests.hpp>

#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/IoBackend.hpp>
#include <core/platform/SignalClaim.hpp>
#include <core/platform/Wakeup.hpp>

#include <array>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>

#include <windows.h>

namespace core::net
{

namespace
{
    /// When the console handler returns for an event.
    enum class HandlerReturn : std::uint8_t
    {
        AtOnce = 0,       ///< The process lives on after the handler returns: nothing to wait for.
        WhenAcknowledged, ///< The system ends the process when the handler returns: it waits for
                          ///< acknowledge() or destruction, for at most ConsoleCloseGrace.
    };

    /// One console control event, the request it is, and when its handler returns.
    struct ControlRow
    {
        DWORD control;
        TerminationRequest request;
        HandlerReturn handlerReturn;
    };

    /// The console control events termination requests answer. A new one is a row here.
    constexpr auto ControlRows = std::array {
        ControlRow { .control = CTRL_C_EVENT,
                     .request = TerminationRequest::Interrupt,
                     .handlerReturn = HandlerReturn::AtOnce },
        ControlRow { .control = CTRL_BREAK_EVENT,
                     .request = TerminationRequest::Interrupt,
                     .handlerReturn = HandlerReturn::AtOnce },
        ControlRow { .control = CTRL_CLOSE_EVENT,
                     .request = TerminationRequest::ConsoleClose,
                     .handlerReturn = HandlerReturn::WhenAcknowledged },
        ControlRow { .control = CTRL_LOGOFF_EVENT,
                     .request = TerminationRequest::ConsoleClose,
                     .handlerReturn = HandlerReturn::WhenAcknowledged },
        ControlRow { .control = CTRL_SHUTDOWN_EVENT,
                     .request = TerminationRequest::ConsoleClose,
                     .handlerReturn = HandlerReturn::WhenAcknowledged },
    };

    /// The signal numbers claimed, so that a platform::SignalHandler -- whose console handler is its
    /// SIGINT -- and termination requests are not both installed.
    constexpr auto ClaimedSignals = std::array { SIGINT, SIGTERM };

    /// What the console handler reaches. Process-wide because the handler is a plain function; at
    /// most one object is alive, which its SignalClaim guarantees.
    struct SharedState
    {
        std::mutex mutex;
        std::condition_variable acknowledged;    ///< Notified by acknowledge() and by destruction.
        std::deque<TerminationRequest> requests; ///< Not yet answered, oldest first.
        platform::Wakeup* wakeup = nullptr;      ///< The live object's, or null.
        std::uint64_t held = 0;                  ///< Requests whose handler waits for acknowledge().
        std::uint64_t acknowledgedThrough = 0;   ///< The value of @c held at the last acknowledge().
    };

    /// @return The state, which is never destroyed: an object alive when the process exits is
    ///         destroyed during static destruction, after an ordinary static would have been, and the
    ///         console handler's thread may still run then.
    [[nodiscard]] SharedState& sharedState()
    {
        // Leaked on purpose, the one way to outlive every user; the process's end reclaims it.
        static auto& state = *new SharedState {};
        return state;
    }

    BOOL WINAPI onConsoleControl(DWORD control)
    {
        for (auto const& row: ControlRows)
        {
            if (row.control != control)
                continue;
            auto& state = sharedState();
            auto lock = std::unique_lock { state.mutex };
            if (state.wakeup == nullptr)
                return FALSE;
            state.requests.push_back(row.request);
            state.wakeup->signal();
            if (row.handlerReturn == HandlerReturn::WhenAcknowledged)
            {
                // Returning ends the process: hold it until the owner has acted on this request, the
                // object is gone, or the grace Windows allows is nearly spent.
                auto const mine = ++state.held;
                std::ignore = state.acknowledged.wait_for(lock, ConsoleCloseGrace, [&state, mine] {
                    return state.acknowledgedThrough >= mine || state.wakeup == nullptr;
                });
            }
            return TRUE;
        }
        return FALSE;
    }

    /// The live object: the claim, the wakeup and the installed handler.
    class WindowsTerminationRequests final: public ITerminationRequests
    {
      public:
        WindowsTerminationRequests(EventLoop& loop,
                                   platform::SignalClaim claim,
                                   std::unique_ptr<platform::Wakeup> wakeup) noexcept:
            _loop { &loop }, _claim { std::move(claim) }, _wakeup { std::move(wakeup) }
        {
        }

        WindowsTerminationRequests(WindowsTerminationRequests const&) = delete;
        WindowsTerminationRequests& operator=(WindowsTerminationRequests const&) = delete;
        WindowsTerminationRequests(WindowsTerminationRequests&&) = delete;
        WindowsTerminationRequests& operator=(WindowsTerminationRequests&&) = delete;

        ~WindowsTerminationRequests() override
        {
            SetConsoleCtrlHandler(&onConsoleControl, FALSE);
            {
                auto& state = sharedState();
                auto const lock = std::scoped_lock { state.mutex };
                state.wakeup = nullptr;
                state.requests.clear();
                state.acknowledgedThrough = state.held;
            }
            // A held close handler returns now: nobody is left to acknowledge it.
            sharedState().acknowledged.notify_all();
            // A parked wait unwinds by OperationCancelled, without re-entering a member.
            _loop->notifyHandleClosing(wakeup().nativeHandle(), FdWakePolicy::Cancel);
        }

        async::Task<std::expected<TerminationRequest, NetError>> waitForRequest() override
        {
            while (true)
            {
                if (auto const request = takeRequest())
                    co_return *request;
                try
                {
                    co_await _loop->waitReadable(wakeup().nativeHandle(), HandleKind::Waitable);
                }
                catch (FdRegistrationFailed const& failure)
                {
                    co_return std::unexpected(failure.reason);
                }
            }
        }

        void acknowledge() noexcept override
        {
            auto& state = sharedState();
            {
                auto const lock = std::scoped_lock { state.mutex };
                state.acknowledgedThrough = state.held;
            }
            state.acknowledged.notify_all();
        }

      private:
        /// Takes the oldest request; with none, resets the wakeup under the same lock the handler
        /// signals it under, so a request appended after the check still wakes the next wait.
        [[nodiscard]] std::optional<TerminationRequest> takeRequest() const
        {
            auto& state = sharedState();
            auto const lock = std::scoped_lock { state.mutex };
            if (state.requests.empty())
            {
                wakeup().reset();
                return std::nullopt;
            }
            auto const request = state.requests.front();
            state.requests.pop_front();
            return request;
        }

        /// @return The wakeup the handler signals. Named, so that its reset() is not read as the
        ///         owning pointer's.
        [[nodiscard]] platform::Wakeup const& wakeup() const noexcept { return *_wakeup; }

        EventLoop* _loop;                          ///< Where waits park.
        platform::SignalClaim _claim;              ///< SIGINT and SIGTERM, held.
        std::unique_ptr<platform::Wakeup> _wakeup; ///< What the handler signals.
    };
} // namespace

std::expected<std::unique_ptr<ITerminationRequests>, TerminationSetupError> makeTerminationRequests(
    EventLoop& loop)
{
    auto claim = platform::SignalClaim::acquire(ClaimedSignals);
    if (!claim)
        return std::unexpected(TerminationSetupError::AlreadyHandled);
    auto wakeup = std::unique_ptr<platform::Wakeup> {};
    try
    {
        wakeup = std::make_unique<platform::Wakeup>();
    }
    catch (std::runtime_error const&)
    {
        return std::unexpected(TerminationSetupError::SystemError);
    }

    auto& state = sharedState();
    {
        auto const lock = std::scoped_lock { state.mutex };
        state.requests.clear();
        state.wakeup = wakeup.get();
    }
    if (SetConsoleCtrlHandler(&onConsoleControl, TRUE) == 0)
    {
        auto const lock = std::scoped_lock { state.mutex };
        state.wakeup = nullptr;
        return std::unexpected(TerminationSetupError::SystemError);
    }
    return std::make_unique<WindowsTerminationRequests>(loop, std::move(*claim), std::move(wakeup));
}

} // namespace core::net
