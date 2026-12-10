// SPDX-License-Identifier: Apache-2.0
//
// The thread-safety guarantee of core::fs (Descriptor.hpp), held to the Windows native file system:
// one file system and its descriptors called from several threads at once, with every blocking call
// on a pool and every resumption on another. Run under ThreadSanitizer, which is what proves the
// calls share no unguarded state; the checks afterwards prove they did what each was asked.
#include <core/fs/ConcurrentUseTestSupport.hpp>
#include <core/fs/DescriptorTestSupport.hpp>
#include <core/fs/NativeFileSystem.hpp>
#include <core/platform/Clock.hpp>
#include <core/testing/ScopedTempDir.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using core::fs::test::ConcurrentUse;
using core::fs::test::DescriptorFixture;
using core::fs::test::FixedRandom;
using core::fs::test::PoolExecutors;

TEST_CASE("windows: one native file system and its descriptors serve many threads at once",
          "[fs][native][threading]")
{
    // Declared first, so it is removed only once the pools have run every close still queued.
    auto const directory = core::testing::ScopedTempDir { "core-cpp-fs-threads" };
    auto pools = PoolExecutors {};
    auto const clock = core::platform::SystemWallClock {};
    auto random = FixedRandom { DescriptorFixture::DefaultSecretSeed };
    auto fileSystem = core::fs::makeNativeDescriptorFileSystem(pools.home, pools.blocking, clock, random);
    REQUIRE(fileSystem.has_value());

    auto const problems = ConcurrentUse { **fileSystem, directory.path() }.run();
    for (auto const& problem: problems)
        UNSCOPED_INFO(problem);
    CHECK(problems.empty());
}
