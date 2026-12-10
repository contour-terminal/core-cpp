// SPDX-License-Identifier: Apache-2.0
//
// `core::async::post(executor, fn)`: a callable run on any `IExecutor`, carried in a coroutine
// frame that the executor resumes once or frees unrun (core-cpp#56). The cases over a real pool
// are in `ThreadPoolExecutor_test.cpp`, and those over an `EventLoop` in
// `src/core/net/EventLoopPost_test.cpp`.
#include <core/async/ExecutorContext.hpp>
#include <core/async/IExecutor.hpp>
#include <core/async/ParkedWork.hpp>
#include <core/async/Post.hpp>
#include <core/async/Strand.hpp>
#include <core/async/testing/ManualExecutor.hpp>

#include <catch2/catch_test_macros.hpp>

#include <coroutine>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

using core::async::IExecutor;
using core::async::ParkedWork;
using core::async::Strand;
using core::async::testing::ManualExecutor;

namespace
{

/// An executor whose `submit` refuses the way a strand refuses a hand-off: it disarms the claim,
/// handing the work back to the submitter, and throws.
class DisarmingRefuser final: public IExecutor
{
  public:
    using IExecutor::submit;

    void submit(std::coroutine_handle<> handle) override { submit(ParkedWork { .resume = handle }); }

    void submit(ParkedWork work) override
    {
        work.abandon.disarm();
        throw std::runtime_error { "refused, work handed back" };
    }
};

/// An executor whose `submit` refuses by dropping the work, claim and all, and throws: the claim's
/// release is what frees an unrun callable.
class DroppingRefuser final: public IExecutor
{
  public:
    using IExecutor::submit;

    void submit(std::coroutine_handle<> handle) override { submit(ParkedWork { .resume = handle }); }

    void submit(ParkedWork work) override
    {
        work.abandon.reset();
        throw std::runtime_error { "refused, work dropped" };
    }
};

/// An executor that resumes what it is handed inline, inside `submit`, as a stopped pool does.
class InlineExecutor final: public IExecutor
{
  public:
    using IExecutor::submit;

    void submit(std::coroutine_handle<> handle) override { submit(ParkedWork { .resume = handle }); }

    void submit(ParkedWork work) override
    {
        auto entry = core::async::detail::Parked { std::move(work) };
        entry.resume();
    }
};

/// What a posted callable throws.
struct PostedThrow: std::runtime_error
{
    PostedThrow(): std::runtime_error { "a posted callable threw" } {}
};

} // namespace

TEST_CASE("A posted callable runs exactly once, on the executor, and then releases its captures", "[post]")
{
    auto executor = ManualExecutor {};
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;
    auto ranOn = static_cast<IExecutor*>(nullptr);

    core::async::post(executor, [capture, &calls, &ranOn] {
        ++calls;
        ranOn = core::async::currentExecutor();
    });

    CHECK(calls == 0);
    CHECK(executor.pending() == 1);
    CHECK(capture.use_count() == 2);

    CHECK(executor.drain() == 1);
    CHECK(calls == 1);
    CHECK(ranOn == &executor);
    CHECK(capture.use_count() == 1);

    CHECK(executor.drain() == 0);
    CHECK(calls == 1);
}

TEST_CASE("A move-only callable can be posted", "[post]")
{
    auto executor = ManualExecutor {};
    auto seen = 0;
    auto owned = std::make_unique<int>(42);

    core::async::post(executor, [owned = std::move(owned), &seen] { seen = *owned; });
    std::ignore = executor.drain();

    CHECK(seen == 42);
}

TEST_CASE("A posted lvalue callable is copied, and the caller's copy stays usable", "[post]")
{
    auto executor = ManualExecutor {};
    auto calls = 0;
    auto const callable = [&calls] {
        ++calls;
    };

    core::async::post(executor, callable);
    core::async::post(executor, callable);
    callable();
    std::ignore = executor.drain();

    CHECK(calls == 3);
}

TEST_CASE("Posted callables run in the order the executor runs them", "[post]")
{
    auto executor = ManualExecutor {};
    auto order = std::vector<int> {};
    order.reserve(3);

    for (auto const value: { 1, 2, 3 })
        core::async::post(executor, [&order, value] { order.push_back(value); });
    std::ignore = executor.drain();

    CHECK(order == std::vector { 1, 2, 3 });
}

TEST_CASE("A callable still queued when the executor goes away is destroyed uncalled, and its "
          "captures released",
          "[post]")
{
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;
    {
        auto executor = ManualExecutor {};
        core::async::post(executor, [capture, &calls] { ++calls; });
        CHECK(capture.use_count() == 2);
    }
    CHECK(calls == 0);
    CHECK(capture.use_count() == 1);
}

TEST_CASE("A callable queued on a strand that closes is destroyed uncalled, and its captures released",
          "[post][Strand]")
{
    auto base = ManualExecutor {};
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;
    {
        auto strand = Strand { base };
        core::async::post(strand, [capture, &calls] { ++calls; });
        CHECK(capture.use_count() == 2);
    }
    // The strand's pump is still queued on the base; it finds the strand closed and ends.
    std::ignore = base.drain();
    CHECK(calls == 0);
    CHECK(capture.use_count() == 1);
}

TEST_CASE("A callable posted to a strand runs on the strand", "[post][Strand]")
{
    auto base = ManualExecutor {};
    auto strand = Strand { base };
    auto onStrand = false;

    core::async::post(strand, [&strand, &onStrand] { onStrand = strand.runningHere(); });
    std::ignore = base.drain();

    CHECK(onStrand);
}

TEST_CASE("A post whose executor refuses it throws, and frees the callable uncalled", "[post]")
{
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;

    SECTION("work handed back by a disarmed claim")
    {
        auto executor = DisarmingRefuser {};
        CHECK_THROWS_AS(core::async::post(executor, [capture, &calls] { ++calls; }), std::runtime_error);
    }
    SECTION("work dropped with its claim")
    {
        auto executor = DroppingRefuser {};
        CHECK_THROWS_AS(core::async::post(executor, [capture, &calls] { ++calls; }), std::runtime_error);
    }

    CHECK(calls == 0);
    CHECK(capture.use_count() == 1);
}

TEST_CASE("A callable run inline by the executor that was handed it runs once", "[post]")
{
    auto executor = InlineExecutor {};
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;

    core::async::post(executor, [capture, &calls] { ++calls; });

    CHECK(calls == 1);
    CHECK(capture.use_count() == 1);
}

#if !defined(_MSC_VER) || defined(__clang__)
// Under MSVC's cl a throw out of a posted callable ends the process, as a strand task's does
// (Strand.hpp); the canary there is what holds that branch.

TEST_CASE("What a posted callable throws reaches whoever resumed it, and the executor goes on",
          "[post][exceptions]")
{
    auto executor = ManualExecutor {};
    auto const capture = std::make_shared<int>(0);
    auto after = 0;

    core::async::post(executor, [capture] { throw PostedThrow {}; });
    core::async::post(executor, [&after] { ++after; });

    CHECK_THROWS_AS(executor.runOne(), PostedThrow);
    // Released as the exception leaves the callable, as a strand frees a posted call that throws --
    // not when the dead frame is reaped.
    CHECK(capture.use_count() == 1);
    CHECK(after == 0);

    CHECK(executor.drain() == 1);
    CHECK(after == 1);
}

TEST_CASE("Callables that throw in turn on one thread each release their captures once", "[post][exceptions]")
{
    // Each throw leaves a dead frame for the thread's reaper, and the next throw frees it: the
    // frame's destruction from that state must not touch the callable a second time. Clang 22 and
    // 23 at -O2 destroyed it as though it were still at its first suspension, which released the
    // previous round's captures again.
    auto executor = ManualExecutor {};
    for (auto const round: std::views::iota(0, 4))
    {
        auto capture = std::make_shared<int>(round);
        core::async::post(executor, [capture] { throw PostedThrow {}; });
        CHECK_THROWS_AS(executor.runOne(), PostedThrow);
        INFO("round " << round);
        CHECK(capture.use_count() == 1);
        CHECK(*capture == round);
    }
}

TEST_CASE("A callable that an executor runs inline, and that throws, propagates out of post once",
          "[post][exceptions]")
{
    auto executor = InlineExecutor {};
    auto const capture = std::make_shared<int>(0);
    auto calls = 0;

    CHECK_THROWS_AS(core::async::post(executor,
                                      [capture, &calls] {
                                          ++calls;
                                          throw PostedThrow {};
                                      }),
                    PostedThrow);

    CHECK(calls == 1);
    CHECK(capture.use_count() == 1);
}

TEST_CASE("A callable posted to a strand that throws takes the way a strand task's throw takes",
          "[post][Strand][exceptions]")
{
    auto base = ManualExecutor {};
    auto strand = Strand { base };
    auto after = 0;

    core::async::post(strand, [] { throw PostedThrow {}; });
    core::async::post(strand, [&after] { ++after; });

    CHECK_THROWS_AS(base.runOne(), PostedThrow);
    std::ignore = base.drain();
    CHECK(after == 1);
}
#endif
