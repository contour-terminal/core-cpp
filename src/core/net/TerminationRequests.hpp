// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// `ITerminationRequests`: the requests an operator makes to end a process -- Ctrl-C, `kill`, a
/// closed console window -- as something a coroutine awaits on an @c EventLoop.
///
/// **POSIX** installs a `sigaction` handler for SIGINT and SIGTERM that writes one byte per request
/// into a self-pipe, and nothing else: `write` is async-signal-safe and the handler restores `errno`.
/// The loop watches the read end. That is correct whichever thread the kernel delivers the signal to,
/// so a program may create its threads before or after the factory. A `signalfd` would not be: it
/// sees a signal only while every thread blocks it, and a thread created before the mask was set
/// takes the default action instead, which ends the process.
///
/// **Windows** installs a console control handler (`SetConsoleCtrlHandler`) that records the request
/// and wakes the loop through a @c platform::Wakeup. Ctrl-C and Ctrl-Break are @c Interrupt; closing
/// the console, logging off and shutting down are @c ConsoleClose. The system ends the process as
/// soon as the handler of a close returns, so for those the handler does not return at once: it
/// holds the system's thread until the owner calls @c ITerminationRequests::acknowledge -- having
/// done what it does before it ends -- or the object is destroyed, and for at most
/// @c ConsoleCloseGrace, inside the few seconds Windows grants before it ends the process anyway.
///
/// **Inherited by a forked child (POSIX).** `fork` copies the handler and the pipe: until the child
/// calls `exec` -- which resets a caught signal to its default and closes the close-on-exec pipe --
/// a SIGINT or SIGTERM sent to the child is written into the PARENT's pipe, and the parent's next
/// wait answers it. A child that runs on without `exec` sets the dispositions it wants first. A
/// Windows child process inherits neither.
///
/// **One per process, and a partition with @c platform::SignalHandler.** Signal dispositions are
/// process-wide, so the factory claims SIGINT and SIGTERM through @c platform::SignalClaim and refuses
/// (@c TerminationSetupError::AlreadyHandled) when anything else holds either one -- a second
/// termination-request object, or a @c platform::SignalHandler, which takes SIGINT when it can. A
/// SignalHandler initialized while termination requests are alive keeps its job-control signals and
/// leaves SIGINT alone. Destruction restores the dispositions the factory found.

#include <core/async/Task.hpp>
#include <core/net/NetError.hpp>
#include <core/net/NetExport.hpp>

#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <string_view>

namespace core::net
{

class EventLoop;

/// What the operator asked for.
enum class TerminationRequest : std::uint8_t
{
    Interrupt = 0, ///< SIGINT; Ctrl-C or Ctrl-Break at a Windows console.
    Terminate,     ///< SIGTERM: `kill`, a service manager stopping the process.
    ConsoleClose,  ///< Windows: the console window closed, the user logs off, the system shuts down.
};

/// @param request The request to name.
/// @return Its name, lower-case, as a log line carries it: "interrupt", "terminate", "console close".
[[nodiscard]] constexpr std::string_view toString(TerminationRequest request) noexcept
{
    switch (request)
    {
        case TerminationRequest::Interrupt: return "interrupt";
        case TerminationRequest::Terminate: return "terminate";
        case TerminationRequest::ConsoleClose: return "console close";
    }
    return "unknown termination request";
}

/// Why @c makeTerminationRequests made nothing.
enum class TerminationSetupError : std::uint8_t
{
    AlreadyHandled = 0, ///< Another owner holds one of the signals: a second termination-request
                        ///< object, or a @c platform::SignalHandler holding SIGINT.
    SystemError,        ///< The operating system refused the pipe, the handler or the wakeup.
};

/// How long, at most, the Windows console handler holds a @c TerminationRequest::ConsoleClose for
/// @c ITerminationRequests::acknowledge: under the five seconds Windows waits on a closed console
/// before it ends the process regardless.
inline constexpr auto ConsoleCloseGrace = std::chrono::milliseconds { 4500 };

/// The termination requests made to this process, one at a time.
///
/// **Destroy it on its loop's thread**, or with the loop not running: destruction tells the loop
/// that the channel a wait may be parked on is closing, which only the loop's own thread may do.
class ITerminationRequests
{
  public:
    ITerminationRequests() = default;
    /// Restores the dispositions the factory found; on the loop's thread, or with it not running.
    virtual ~ITerminationRequests() = default;
    ITerminationRequests(ITerminationRequests const&) = delete;
    ITerminationRequests& operator=(ITerminationRequests const&) = delete;
    ITerminationRequests(ITerminationRequests&&) = delete;
    ITerminationRequests& operator=(ITerminationRequests&&) = delete;

    /// Waits for the next request this object has not yet answered with.
    ///
    /// Requests are kept from the moment the factory returns, oldest first: one that arrives while
    /// nothing waits -- while a server is still loading, say -- is the answer of the next call
    /// rather than lost. One wait at a time, on the loop the object was made for; the object must
    /// outlive the wait, and destroying it ends a parked one with @c async::OperationCancelled.
    /// @return The request; or a @c NetError if the loop refused to watch the channel.
    /// @throws async::OperationCancelled when the awaiting flow's stop token is triggered.
    [[nodiscard]] virtual async::Task<std::expected<TerminationRequest, NetError>> waitForRequest() = 0;

    /// Says that the requests answered so far have been acted on, as far as the program will before
    /// it ends: on Windows, the held @c TerminationRequest::ConsoleClose handler returns, and the
    /// system ends the process. Call it once the shutdown a close asks for has done what must be
    /// done; without it, a close ends the process after @c ConsoleCloseGrace. Nothing waits for it
    /// on POSIX, where it does nothing. Callable from any thread.
    virtual void acknowledge() noexcept = 0;
};

/// Starts receiving termination requests for this process.
///
/// At most one is alive per process. It refuses the signals @c platform::SignalHandler holds. POSIX:
/// a `sigaction` handler (`SA_RESTART`) and a self-pipe, async-signal-safe. Windows: a console
/// control handler and a loop wake. Destruction restores the previous dispositions; it happens on
/// @p loop's thread, or with @p loop not running.
/// @param loop The loop the waits run on; it must outlive the result.
/// @return The requests; @c TerminationSetupError::AlreadyHandled if SIGINT or SIGTERM already has
///         an owner; @c TerminationSetupError::SystemError if the system refused the setup.
[[nodiscard]] CORE_NET_API std::expected<std::unique_ptr<ITerminationRequests>, TerminationSetupError>
makeTerminationRequests(EventLoop& loop);

} // namespace core::net
