// SPDX-License-Identifier: Apache-2.0
//
// No heap block a secret write frees holds the secret (core-cpp#107). SecretWrite_test.cpp proves
// that the buffer of the SecretBytes is wiped; this proves that nothing else holds the key when it
// is freed: no copy an implementation makes into a vector of its own, and no SecretBytes that the
// default wipe, secureZero, left as it was. This binary replaces the global allocation functions to
// read each block as it is released, which is why it is a binary of its own: a replacement reaches
// every test linked beside it.
#include <core/fs/Descriptor.hpp>
#include <core/fs/DescriptorTestSupport.hpp>
#include <core/testing/ReplacedGlobalAllocation.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>

namespace
{

/// What precedes each allocation: its size, and room to keep the storage after it aligned.
constexpr auto HeaderBytes = std::size_t { alignof(std::max_align_t) };

/// A key no other block of the case holds by chance.
constexpr auto Key = std::string_view { "core-cpp#107: a key no freed block may hold" };

/// Whether released blocks are read for the key: only while the secret write runs, because the
/// case's own reads of the file afterwards hold the key in blocks nobody needs to wipe.
std::atomic<bool> scanning { false };

/// How many released blocks held the key while scanning.
std::atomic<std::size_t> blocksHoldingKey { 0 };

/// The two calls that take a secret.
enum class SecretCall : std::uint8_t
{
    Write,  ///< `writeSecret(bytes, 0)`.
    Append, ///< `appendSecret(bytes)`.
};

} // namespace

void* core::testing::replacedAllocate(std::size_t size)
{
    auto* const block = static_cast<std::byte*>(std::malloc(HeaderBytes + size));
    if (block == nullptr)
        throw std::bad_alloc {};
    std::memcpy(block, &size, sizeof(size));
    return block + HeaderBytes;
}

void core::testing::replacedRelease(void* storage) noexcept
{
    if (storage == nullptr)
        return;
    auto* const block = static_cast<std::byte*>(storage) - HeaderBytes;
    auto size = std::size_t { 0 };
    std::memcpy(&size, block, sizeof(size));
    if (scanning.load())
    {
        auto const held = std::span { static_cast<std::byte const*>(storage), size };
        if (!std::ranges::search(held, std::as_bytes(std::span { Key })).empty())
            blocksHoldingKey.fetch_add(1);
    }
    std::free(block);
}

TEST_CASE("secret write: no block freed during the call holds the key", "[fs][secret]")
{
    using core::fs::DescriptorFlags;
    using core::fs::OpenFlags;
    using core::fs::SymlinkPolicy;
    using core::fs::test::DescriptorFixture;
    using core::fs::test::FixtureKind;

    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    auto const call = GENERATE(SecretCall::Write, SecretCall::Append);
    fixture.createFile("key", "");
    auto file = fixture.run(fixture.root().openAt(
        SymlinkPolicy::NoFollow, "key", OpenFlags::None, DescriptorFlags::Read | DescriptorFlags::Write));
    REQUIRE(file.has_value());
    auto& descriptor = **file;

    blocksHoldingKey.store(0);
    scanning.store(true);
    auto const written = call == SecretCall::Append
                             ? fixture.run(descriptor.appendSecret(core::fs::test::secretOf(Key)))
                             : fixture.run(descriptor.writeSecret(core::fs::test::secretOf(Key), 0));
    scanning.store(false);

    CHECK(blocksHoldingKey.load() == 0);
    REQUIRE(written.has_value());
    CHECK(*written == Key.size());
    auto const chunk = fixture.run(descriptor.read(DescriptorFixture::MaxReadChunk, 0));
    REQUIRE(chunk.has_value());
    CHECK(core::fs::test::textOf(chunk->bytes) == Key);
}
