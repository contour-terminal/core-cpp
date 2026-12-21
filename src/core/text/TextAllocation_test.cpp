// SPDX-License-Identifier: Apache-2.0
//
// What a refusal costs in memory. A binary of its own: it replaces the global allocation functions,
// which would reach every case linked beside it.
#include <core/testing/ReplacedGlobalAllocation.hpp>
#include <core/text/DomainName.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <new>
#include <string>

namespace
{

/// Whether allocations are counted now.
std::atomic<bool> counting { false };

/// The largest allocation served while counting.
std::atomic<std::size_t> largestAllocation { 0 };

/// The sum of the allocations served while counting.
std::atomic<std::size_t> allocatedBytes { 0 };

/// Counts the allocations of its scope.
class AllocationCount
{
  public:
    AllocationCount() noexcept
    {
        largestAllocation = 0;
        allocatedBytes = 0;
        counting = true;
    }
    AllocationCount(AllocationCount const&) = delete;
    AllocationCount(AllocationCount&&) = delete;
    AllocationCount& operator=(AllocationCount const&) = delete;
    AllocationCount& operator=(AllocationCount&&) = delete;
    ~AllocationCount() { counting = false; }
};

} // namespace

void* core::testing::replacedAllocate(std::size_t size)
{
    if (counting.load(std::memory_order_relaxed))
    {
        auto largest = largestAllocation.load(std::memory_order_relaxed);
        while (size > largest && !largestAllocation.compare_exchange_weak(largest, size))
        {
        }
        allocatedBytes.fetch_add(size, std::memory_order_relaxed);
    }
    if (auto* const storage = std::malloc(size == 0 ? 1 : size))
        return storage;
    throw std::bad_alloc {};
}

void core::testing::replacedRelease(void* storage) noexcept
{
    std::free(storage);
}

TEST_CASE("toAsciiDomainName refuses 1 MiB allocating at most twice its input bound",
          "[text][DomainName][allocation]")
{
    auto const& options = core::text::domainNameProfile("wasi");
    auto const input = std::string(std::size_t { 1 } << 20U, 'a');
    auto result = std::expected<std::string, core::text::DomainNameError> {};
    {
        auto const count = AllocationCount {};
        result = core::text::toAsciiDomainName(input, options);
    }
    CHECK(result == std::unexpected { core::text::DomainNameError::TooLong });
    CHECK(largestAllocation.load() <= 2 * options.maxInputBytes);
    CHECK(allocatedBytes.load() <= 2 * options.maxInputBytes);
}
