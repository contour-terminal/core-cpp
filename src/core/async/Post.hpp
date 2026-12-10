// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// `post(executor, fn)` — a callable run on any @c IExecutor, carried in one allocation.
///
/// `IExecutor` takes coroutines only, and a callable has no frame for an executor to resume. This
/// gives it one: a minimal coroutine that holds the callable by value and calls it when resumed,
/// handed over as @c ParkedWork whose claim names that frame, so an executor that abandons what
/// it holds frees an unrun callable with its captures rather than leaking it (core-cpp#56).
///
/// A free function rather than a member of `IExecutor`, because a member would be hidden by every
/// executor that already has a `post` of its own -- `Strand::post`, `EventLoop::post` -- and which
/// one a call reached would then depend on the static type it was made through: the hazard the
/// `using IExecutor::submit;` rule exists for, in a name no `using` could fix without changing what
/// those members do.

#include <core/async/IExecutor.hpp>
#include <core/async/ParkedWork.hpp>
#include <core/async/Strand.hpp>

#include <array>
#include <concepts>
#include <coroutine>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <type_traits>
#include <utility>
#include <version>

namespace core::async
{

namespace detail
{

    /// The unit a posted call's storage is counted in: aligned as `operator new` aligns, so the
    /// frame placed after the header is too.
    struct alignas(__STDCPP_DEFAULT_NEW_ALIGNMENT__) PostedChunk
    {
        std::array<std::byte, __STDCPP_DEFAULT_NEW_ALIGNMENT__> bytes; ///< Storage, never read as such.
    };

    /// Where a posted call's frame stands, for `post` to read after a `submit` that threw.
    enum class PostedPhase : std::uint8_t
    {
        Queued = 0, ///< Made and not yet resumed: whoever holds it may free it uncalled.
        Running,    ///< Resumed: the callable has been called, or is being called.
        Freed,      ///< The frame is gone.
    };

    /// What sits in front of a posted call's coroutine frame, in the same allocation.
    ///
    /// **The claim's state lives here, and that is the one allocation.** A `ParkedWork` claim is a
    /// `std::shared_ptr<AbandonState>`, which for a `DetachedTask` is a second allocation beside the
    /// frame. Here the frame and the state are both inside one `std::shared_ptr` block, and the claim
    /// is an aliasing pointer into it: the frame holds one reference and every claim another, so
    /// the state outlives whichever of them goes last -- a claim released after the frame freed
    /// itself, or the frame of a call that threw, freed by the thread's reaper after its claim.
    struct PostedFrameHeader
    {
        /// The frame's own reference to the block, given up when the frame is freed.
        std::shared_ptr<PostedChunk[]> block;

        /// The claims' shared state, made once the frame's handle is known (`get_return_object`).
        std::optional<AbandonState> state;

        /// Where the frame stands.
        PostedPhase phase { PostedPhase::Queued };
    };

    static_assert(std::is_trivially_destructible_v<AbandonState>,
                  "a posted call's AbandonState is never destroyed, only its storage freed: the "
                  "block's last reference may be a claim that outlives the frame");

    /// How the frame's `operator new` tells its promise where the header is: one per post, on the
    /// poster's stack, read only while the coroutine's ramp runs.
    struct PostedSlot
    {
        PostedFrameHeader* header { nullptr }; ///< Set by the frame's `operator new`.
    };

    /// The coroutine that carries a posted callable. Lazy: the executor's resumption runs it.
    class PostedFrame final
    {
      public:
        /// The promise; the standard looks up `PostedFrame::promise_type`.
        class promise_type final
        {
          public:
            /// How many chunks the header takes, in front of the frame.
            static constexpr std::size_t HeaderChunks =
                (sizeof(PostedFrameHeader) + sizeof(PostedChunk) - 1) / sizeof(PostedChunk);

            /// Allocates the frame behind its header, in one `std::shared_ptr` block.
            /// @param size The frame's size.
            /// @param slot Where the header is recorded for the promise.
            /// @return The frame's storage.
            /// @throws std::bad_alloc
            template <typename... Params>
            [[nodiscard]] static void* operator new(std::size_t size,
                                                    PostedSlot* slot,
                                                    Params const&... /*params*/)
            {
                auto const chunks = HeaderChunks + ((size + sizeof(PostedChunk) - 1) / sizeof(PostedChunk));
#ifdef __cpp_lib_smart_ptr_for_overwrite
                auto block = std::make_shared_for_overwrite<PostedChunk[]>(chunks);
#else
                auto block = std::make_shared<PostedChunk[]>(chunks);
#endif
                auto* const storage = block.get();
                slot->header = ::new (static_cast<void*>(storage))
                    PostedFrameHeader { .block = std::move(block), .state = std::nullopt };
                return storage + HeaderChunks;
            }

            /// The usual form, declared beside the usual `operator delete` below and never defined: a
            /// coroutine's frame is allocated through the overload above, which the standard has the
            /// compiler prefer because it takes the coroutine's parameters ([dcl.fct.def.coroutine]).
            /// A frame allocated through this one would have no header, so where that ever happened
            /// the program would not link.
            /// @param size The frame's size.
            /// @return Never: not defined.
            [[nodiscard]] static void* operator new(std::size_t size);

            /// Frees the frame: gives up its reference to the block, which goes once no claim holds
            /// one either.
            /// @param frame What `operator new` returned.
            static void operator delete(void* frame, std::size_t /*size*/) noexcept
            {
                auto& header = headerOf(frame);
                header.phase = PostedPhase::Freed;
                auto const released = std::move(header.block);
            }

            /// @param slot Where `operator new` recorded the header.
            template <typename... Params>
            explicit promise_type(PostedSlot* slot, Params const&... /*params*/) noexcept:
                _header(slot->header)
            {
            }

            /// Makes the claims' state, now that the frame's handle exists.
            /// @return The coroutine, suspended before its body.
            [[nodiscard]] PostedFrame get_return_object() noexcept
            {
                auto const handle = std::coroutine_handle<promise_type>::from_promise(*this);
                _header->state.emplace(handle);
                return PostedFrame { handle };
            }

            /// Marks the frame as running when the executor resumes it.
            struct Start
            {
                PostedFrameHeader* header; ///< The frame's header.

                [[nodiscard]] bool await_ready() const noexcept { return false; }
                void await_suspend(std::coroutine_handle<> /*self*/) const noexcept {}
                void await_resume() const noexcept { header->phase = PostedPhase::Running; }
            };

            /// @return Suspended until the executor resumes it.
            [[nodiscard]] Start initial_suspend() const noexcept { return Start { _header }; }

            /// Frees the frame once the callable has returned: nothing awaits it.
            [[nodiscard]] std::suspend_never final_suspend() const noexcept { return {}; }

            void return_void() const noexcept {}

            /// The callable threw: Strand's policy for a task's throw. The exception propagates to
            /// whoever resumed the frame -- out of the executor's resumption -- and the frame, left
            /// suspended at its final point, goes to the thread's reaper, as a strand's dead pump
            /// does. Under MSVC's `cl` the process ends instead, as a strand's does.
            [[noreturn]] void unhandled_exception()
            {
#if defined(_MSC_VER) && !defined(__clang__)
                taskThrewUnderMsvc("core::async::post");
#else
                buryDeadFrame(std::coroutine_handle<promise_type>::from_promise(*this));
                throw;
#endif
            }

            /// @return The claims' shared state, as an aliasing reference into the frame's block.
            [[nodiscard]] std::shared_ptr<AbandonState> sharedState() const noexcept
            {
                return std::shared_ptr<AbandonState> { _header->block, &*_header->state };
            }

            /// @return Where the frame stands. Meaningful while the frame or a claim holds the block.
            [[nodiscard]] PostedFrameHeader const& header() const noexcept { return *_header; }

          private:
            /// @param frame What `operator new` returned.
            /// @return The header in front of it.
            [[nodiscard]] static PostedFrameHeader& headerOf(void* frame) noexcept
            {
                auto* const storage = static_cast<PostedChunk*>(frame) - HeaderChunks;
                return *std::launder(reinterpret_cast<PostedFrameHeader*>(storage));
            }

            PostedFrameHeader* _header;
        };

        /// @param handle The frame.
        explicit PostedFrame(std::coroutine_handle<promise_type> handle) noexcept: _handle(handle) {}

        /// @return The frame.
        [[nodiscard]] std::coroutine_handle<promise_type> handle() const noexcept { return _handle; }

      private:
        std::coroutine_handle<promise_type> _handle;
    };

    /// Calls @p fn when resumed, and releases it as the call ends, by return or by throw.
    ///
    /// Held in an optional so that what @p fn captures is released when the call ends rather than
    /// when the frame is freed, which for a call that threw is whenever the reaper next runs -- a
    /// strand frees a posted call that throws at once, and this matches it. A frame freed before it
    /// ran destroys @p fn with its parameters.
    /// @param slot Read by the frame's `operator new` and promise, during the ramp only.
    /// @param fn The callable, engaged.
    /// @return The frame, suspended before its body.
    template <typename F>
    PostedFrame runPosted([[maybe_unused]] PostedSlot* slot, std::optional<F> fn)
    {
        try
        {
            (*fn)();
        }
        catch (...)
        {
            fn.reset();
            throw;
        }
        fn.reset();
        co_return;
    }

} // namespace detail

/// Runs @p fn on @p executor, as one resumption. Callable from any thread an `executor.submit` is.
///
/// **One allocation.** @p fn is moved (or copied) into a minimal coroutine frame, whose claim on
/// the work shares that allocation, and the frame is handed to `executor.submit(ParkedWork)`.
///
/// **Run once, or freed uncalled.** The executor resumes the frame once, which calls @p fn and
/// frees the frame, releasing what @p fn captured. An executor that abandons the work instead --
/// `Strand::close()`, `EventLoop`'s teardown, a `testing::ManualExecutor` destroyed with work
/// queued -- frees the frame unrun, and @p fn is destroyed without being called, its captures
/// released. `ThreadPoolExecutor` never abandons work: a call still queued when it stops runs.
///
/// **What @p fn throws takes the way a strand task's throw takes** (`Strand.hpp`): it propagates
/// to whoever resumed the frame -- out of `ManualExecutor::runOne`, out of an `EventLoop`'s turn,
/// out of a pool's worker thread, which ends the process -- and the executor goes on with what is
/// queued behind it. What @p fn captured is released as the exception leaves. Under MSVC's `cl`
/// the process ends instead, with a message, as it does for a strand.
///
/// **A `submit` that throws** -- an executor refusing the work -- rethrows here, with @p fn not
/// called and destroyed: freed by the executor dropping its claim, or here where the executor
/// handed the work back by disarming it, as a strand does when its base refuses a hand-off. An
/// executor that runs the frame inline inside `submit` (a stopped pool) and whose @p fn throws
/// propagates that exception here too, and the frame is the reaper's.
///
/// Where an executor has a `post` of its own, the two differ: `Strand::post` runs @p fn as a
/// `TaskKind::Callable` task, and this as a `TaskKind::Resumption`; `EventLoop::post` runs a
/// `std::function` in step 1 of a turn and drops it at teardown, and this runs in step 2 with the
/// other resumptions and is freed at teardown. Call it qualified, `core::async::post(loop, fn)`:
/// inside a member of a class that has a `post`, the unqualified name finds the member.
/// @tparam F The callable's type: invocable with no arguments, its result ignored.
/// @param executor Where @p fn runs. Must outlive the call's resumption or abandonment.
/// @param fn The callable.
/// @throws What `executor.submit` throws, what copying or moving @p fn throws, `std::bad_alloc`;
///         and what @p fn throws, where the executor runs it inline.
template <typename F>
    requires std::invocable<std::decay_t<F>&> && std::constructible_from<std::decay_t<F>, F>
void post(IExecutor& executor, F&& fn)
{
    using Callable = std::decay_t<F>;
    auto slot = detail::PostedSlot {};
    auto const call =
        detail::runPosted<Callable>(&slot, std::optional<Callable> { std::in_place, std::forward<F>(fn) });
    auto const handle = call.handle();
    auto const& promise = handle.promise();

    // Held across the submit, so the header can still be read if it throws: by then the executor
    // may have dropped its claim and freed the frame, and with it the frame's reference.
    auto const keep = promise.sharedState();
    try
    {
        executor.submit(ParkedWork { .resume = handle, .abandon = detail::AbandonClaim { keep } });
    }
    catch (...)
    {
        // Still queued means the executor handed it back, disarmed: freeing it is the poster's.
        // Freed means the executor's claim did it; running means it ran inline and threw.
        if (!keep->armed() && slot.header->phase == detail::PostedPhase::Queued)
            handle.destroy();
        throw;
    }
}

} // namespace core::async
