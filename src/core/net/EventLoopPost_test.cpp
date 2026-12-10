// SPDX-License-Identifier: Apache-2.0
//
// `core::async::post(loop, fn)` over an `EventLoop`: the callable is a resumption like any other the
// loop is handed, so it runs in step 2 of a turn, exactly once, and a loop destroyed with it still
// queued frees it uncalled -- where `EventLoop::post(std::function)` runs in step 1 and is dropped
// (core-cpp#56).
#include <core/async/ExecutorContext.hpp>
#include <core/async/IExecutor.hpp>
#include <core/async/Post.hpp>
#include <core/net/testing/TestLoop.hpp>
#include <core/platform/Clock.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>

using core::async::IExecutor;
using core::net::testing::TestLoop;
using core::platform::ManualClock;

namespace
{

/// What a posted callable throws.
struct PostedThrow: std::runtime_error
{
    PostedThrow(): std::runtime_error { "a posted callable threw" } {}
};

} // namespace

TEST_CASE("A callable posted to a loop runs exactly once, in a turn, and then releases its captures",
          "[EventLoop][post]")
{
    auto clock = ManualClock {};
    auto loop = TestLoop { clock };
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;
    auto ranOn = static_cast<IExecutor*>(nullptr);

    core::async::post(loop, [capture, &calls, &ranOn] {
        ++calls;
        ranOn = core::async::currentExecutor();
    });
    CHECK(calls == 0);
    CHECK(loop.pendingSubmissions() == 1);

    std::ignore = loop.drain();
    CHECK(calls == 1);
    CHECK(ranOn == &loop);
    CHECK(capture.use_count() == 1);

    std::ignore = loop.drain();
    CHECK(calls == 1);
}

TEST_CASE("A move-only callable can be posted to a loop", "[EventLoop][post]")
{
    auto clock = ManualClock {};
    auto loop = TestLoop { clock };
    auto seen = 0;
    auto owned = std::make_unique<int>(42);

    core::async::post(loop, [owned = std::move(owned), &seen] { seen = *owned; });
    std::ignore = loop.drain();

    CHECK(seen == 42);
}

TEST_CASE("A callable posted to a loop from another thread runs on the loop's", "[EventLoop][post]")
{
    auto clock = ManualClock {};
    auto loop = TestLoop { clock };
    auto calls = 0;
    auto ranOn = std::thread::id {};

    auto poster = std::thread { [&loop, &calls, &ranOn] {
        core::async::post(loop, [&calls, &ranOn] {
            ++calls;
            ranOn = std::this_thread::get_id();
        });
    } };
    poster.join();
    std::ignore = loop.drain();

    CHECK(calls == 1);
    CHECK(ranOn == std::this_thread::get_id());
}

TEST_CASE("A callable a loop still holds when it is destroyed is freed uncalled, and its captures "
          "released",
          "[EventLoop][post][teardown]")
{
    auto clock = ManualClock {};
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;

    SECTION("handed over and not yet taken up by a turn")
    {
        {
            auto loop = TestLoop { clock };
            core::async::post(loop, [capture, &calls] { ++calls; });
            CHECK(capture.use_count() == 2);
        }
        CHECK(calls == 0);
        CHECK(capture.use_count() == 1);
    }

#if !defined(_MSC_VER) || defined(__clang__)
    SECTION("in the ready queue, behind a turn that threw before draining it")
    {
        {
            auto loop = TestLoop { clock };
            // Step 1 runs the callback on the loop's thread, so the post goes straight to the ready
            // queue; the throw then ends the turn before step 2 drains it.
            loop.post([&loop, capture, &calls] {
                core::async::post(loop, [capture, &calls] { ++calls; });
                throw PostedThrow {};
            });
            CHECK_THROWS_AS(loop.tick(), PostedThrow);
            CHECK(loop.pendingSubmissions() == 1);
        }
        CHECK(calls == 0);
        CHECK(capture.use_count() == 1);
    }
#endif
}

#if !defined(_MSC_VER) || defined(__clang__)
TEST_CASE("What a callable posted to a loop throws leaves the turn, and the loop goes on",
          "[EventLoop][post][exceptions]")
{
    auto clock = ManualClock {};
    auto loop = TestLoop { clock };
    auto const capture = std::make_shared<int>(0);
    auto after = 0;

    core::async::post(loop, [capture] { throw PostedThrow {}; });
    CHECK_THROWS_AS(loop.tick(), PostedThrow);
    CHECK(capture.use_count() == 1);

    core::async::post(loop, [&after] { ++after; });
    std::ignore = loop.drain();
    CHECK(after == 1);
}
#endif
