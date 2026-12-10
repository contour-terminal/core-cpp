// SPDX-License-Identifier: Apache-2.0

#include <core/async/Strand.hpp>

#include <coroutine>
#include <utility>

namespace core::async::detail
{

namespace
{
    /// Holds at most one dead coroutine frame, and frees it when its thread exits.
    class DeadFrameReaper final
    {
      public:
        DeadFrameReaper() noexcept = default;
        DeadFrameReaper(DeadFrameReaper const&) = delete;
        DeadFrameReaper(DeadFrameReaper&&) = delete;
        DeadFrameReaper& operator=(DeadFrameReaper const&) = delete;
        DeadFrameReaper& operator=(DeadFrameReaper&&) = delete;

        ~DeadFrameReaper()
        {
            if (_dead)
                _dead.destroy();
        }

        /// Frees the pump buried before, and keeps @p dead in its place.
        void bury(std::coroutine_handle<> dead) noexcept
        {
            if (auto const previous = std::exchange(_dead, dead))
                previous.destroy();
        }

      private:
        std::coroutine_handle<> _dead;
    };
} // namespace

void buryDeadFrame(std::coroutine_handle<> dead) noexcept
{
    thread_local DeadFrameReaper reaper;
    reaper.bury(dead);
}

FreeingAbandoned::Freeing& FreeingAbandoned::slot() noexcept
{
    constinit thread_local Freeing freeing {};
    return freeing;
}

} // namespace core::async::detail
