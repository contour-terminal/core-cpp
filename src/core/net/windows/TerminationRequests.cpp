// SPDX-License-Identifier: Apache-2.0
//
// Termination requests on Windows: a console control handler records the request and wakes the loop
// through a platform::Wakeup, whose event the loop waits on as a waitable handle.
//
// The system runs a console control handler on a thread of its own, so the queue it appends to is
// guarded by a mutex rather than kept in lock-free atomics: unlike a POSIX signal handler, that
// thread may take a lock.
#include <core/net/TerminationRequests.hpp>

#include <core/async/Task.hpp>
#include <core/net/EventLoop.hpp>
#include <core/net/IoBackend.hpp>
#include <core/platform/SignalClaim.hpp>
#include <core/platform/Wakeup.hpp>

#include <array>
#include <csignal>
#include <deque>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

#include <windows.h>

namespace core::net
{

namespace
{
    /// One console control event, and the request it is.
    struct ControlRow
    {
        DWORD control;
        TerminationRequest request;
    };

    /// The console control events termination requests answer. A new one is a row here.
    constexpr auto ControlRows = std::array {
        ControlRow { .control = CTRL_C_EVENT, .request = TerminationRequest::Interrupt },
        ControlRow { .control = CTRL_BREAK_EVENT, .request = TerminationRequest::Interrupt },
        ControlRow { .control = CTRL_CLOSE_EVENT, .request = TerminationRequest::ConsoleClose },
        ControlRow { .control = CTRL_LOGOFF_EVENT, .request = TerminationRequest::ConsoleClose },
        ControlRow { .control = CTRL_SHUTDOWN_EVENT, .request = TerminationRequest::ConsoleClose },
    };

    /// The signal numbers claimed, so that a platform::SignalHandler -- whose console handler is its
    /// SIGINT -- and termination requests are not both installed.
    constexpr auto ClaimedSignals = std::array { SIGINT, SIGTERM };

    /// What the console handler reaches. Process-wide because the handler is a plain function; at
    /// most one object is alive, which its SignalClaim guarantees.
    struct SharedState
    {
        std::mutex mutex;
        std::deque<TerminationRequest> requests; ///< Not yet answered, oldest first.
        platform::Wakeup* wakeup = nullptr;      ///< The live object's, or null.
    };

    [[nodiscard]] SharedState& sharedState()
    {
        static auto state = SharedState {};
        return state;
    }

    BOOL WINAPI onConsoleControl(DWORD control)
    {
        for (auto const& row: ControlRows)
        {
            if (row.control != control)
                continue;
            auto& state = sharedState();
            auto const lock = std::scoped_lock { state.mutex };
            if (state.wakeup == nullptr)
                return FALSE;
            state.requests.push_back(row.request);
            state.wakeup->signal();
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
            }
            // A parked wait unwinds by OperationCancelled, without re-entering a member.
            _loop->notifyHandleClosing(_wakeup->nativeHandle(), FdWakePolicy::Cancel);
        }

        async::Task<std::expected<TerminationRequest, NetError>> waitForRequest() override
        {
            while (true)
            {
                if (auto const request = takeRequest())
                    co_return *request;
                try
                {
                    co_await _loop->waitReadable(_wakeup->nativeHandle(), HandleKind::Waitable);
                }
                catch (FdRegistrationFailed const& failure)
                {
                    co_return std::unexpected(failure.reason);
                }
            }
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
                _wakeup->reset();
                return std::nullopt;
            }
            auto const request = state.requests.front();
            state.requests.pop_front();
            return request;
        }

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
