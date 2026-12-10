// SPDX-License-Identifier: Apache-2.0
//
// SecretBytes wipes the one buffer it owns before it lets it go, and makes no other. The wipe is
// observed through the seam its constructor offers: a recorder that keeps what the buffer held,
// wipes it with secureZero, and keeps what it holds afterwards.
#include <core/SecretBytes.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

using core::SecretBytes;

namespace
{

/// One wipe the recorder was handed.
struct WipeRecord
{
    std::byte const* address;      ///< Where the buffer was.
    std::vector<std::byte> before; ///< What it held when the wipe began.
    std::vector<std::byte> after;  ///< What it held when the wipe was done.
};

/// @return Every wipe since the last `clear()`, in order.
std::vector<WipeRecord>& wipes()
{
    static auto records = std::vector<WipeRecord> {};
    return records;
}

/// A @c SecretBytes::Wipe that wipes with secureZero and records what it saw.
void recordingWipe(std::span<std::byte> bytes) noexcept
{
    auto before = std::vector<std::byte>(bytes.begin(), bytes.end());
    core::secureZero(bytes);
    wipes().push_back(WipeRecord {
        .address = bytes.data(),
        .before = std::move(before),
        .after = std::vector<std::byte>(bytes.begin(), bytes.end()),
    });
}

constexpr auto Key = std::to_array<std::byte>({ std::byte { 0x4B }, std::byte { 0x45 }, std::byte { 0x59 } });

[[nodiscard]] bool allZero(std::span<std::byte const> bytes)
{
    return std::ranges::all_of(bytes, [](std::byte value) { return value == std::byte { 0 }; });
}

} // namespace

static_assert(!std::is_copy_constructible_v<SecretBytes>, "a secret is never copied by accident");
static_assert(!std::is_copy_assignable_v<SecretBytes>, "a secret is never copied by accident");
static_assert(std::is_nothrow_move_constructible_v<SecretBytes>);
static_assert(std::is_nothrow_move_assignable_v<SecretBytes>);

TEST_CASE("SecretBytes holds a copy of its bytes, in storage of its own", "[base][secret-bytes]")
{
    auto const secret = SecretBytes { Key };
    REQUIRE(secret.size() == Key.size());
    CHECK_FALSE(secret.empty());
    CHECK(std::ranges::equal(secret, Key));
    CHECK(secret.data() != Key.data());
    auto const view = std::span<std::byte const> { secret };
    CHECK(view.data() == secret.data());
    CHECK(view.size() == secret.size());
}

TEST_CASE("SecretBytes wipes its buffer when it is destroyed", "[base][secret-bytes]")
{
    wipes().clear();
    auto const* address = static_cast<std::byte const*>(nullptr);
    {
        auto const secret = SecretBytes { Key, &recordingWipe };
        address = secret.data();
        CHECK(wipes().empty());
    }
    REQUIRE(wipes().size() == 1);
    CHECK(wipes().front().address == address);
    CHECK(std::ranges::equal(wipes().front().before, Key));
    CHECK(wipes().front().after.size() == Key.size());
    CHECK(allZero(wipes().front().after));
}

TEST_CASE("SecretBytes hands its buffer over on a move, without a copy or a wipe", "[base][secret-bytes]")
{
    // Reading the source after the move is the point of the case. It is held the way an owner holds
    // one, behind a pointer, as `Strand_test.cpp` holds its moved-from `ResumeTarget`, so
    // clang-analyzer's use-after-move check does not read the deliberate read as a mistake.
    wipes().clear();
    auto const source = std::make_unique<SecretBytes>(Key, &recordingWipe);
    auto const* address = source->data();
    {
        auto const moved = SecretBytes { std::move(*source) };
        CHECK(moved.data() == address);
        CHECK(std::ranges::equal(moved, Key));
        CHECK(source->empty());
        CHECK(source->data() == nullptr);
        CHECK(wipes().empty());
    }
    REQUIRE(wipes().size() == 1);
    CHECK(wipes().front().address == address);
    CHECK(allZero(wipes().front().after));
}

TEST_CASE("SecretBytes wipes the buffer a move assignment replaces", "[base][secret-bytes]")
{
    wipes().clear();
    auto target = SecretBytes { Key, &recordingWipe };
    auto const* replaced = target.data();
    auto source = SecretBytes { std::array { std::byte { 1 }, std::byte { 2 } }, &recordingWipe };
    auto const* kept = source.data();

    target = std::move(source);
    REQUIRE(wipes().size() == 1);
    CHECK(wipes().front().address == replaced);
    CHECK(std::ranges::equal(wipes().front().before, Key));
    CHECK(allZero(wipes().front().after));
    CHECK(target.data() == kept);
    CHECK(target.size() == 2);
}

TEST_CASE("SecretBytes moved onto itself keeps its buffer and wipes nothing", "[base][secret-bytes]")
{
    // Through a second name, as a self-move happens in practice: an element moved onto itself.
    wipes().clear();
    auto const holder = std::make_unique<SecretBytes>(Key, &recordingWipe);
    auto* const same = holder.get();
    auto const* address = holder->data();

    *same = std::move(*holder);
    CHECK(holder->data() == address);
    CHECK(std::ranges::equal(*holder, Key));
    CHECK(wipes().empty());
}

TEST_CASE("SecretBytes moved into a moved-from one wipes nothing until it goes", "[base][secret-bytes]")
{
    wipes().clear();
    auto first = std::make_unique<SecretBytes>(Key, &recordingWipe);
    auto second = SecretBytes { std::move(*first) };
    auto const* address = second.data();

    *first = std::move(second); // into the moved-from one: nothing held there to wipe
    CHECK(wipes().empty());
    CHECK(first->data() == address);

    first.reset();
    REQUIRE(wipes().size() == 1);
    CHECK(wipes().front().address == address);
    CHECK(allZero(wipes().front().after));
}

TEST_CASE("SecretBytes of nothing owns nothing and wipes nothing", "[base][secret-bytes]")
{
    wipes().clear();
    {
        auto const secret = SecretBytes { std::span<std::byte const> {}, &recordingWipe };
        CHECK(secret.empty());
        CHECK(secret.data() == nullptr);
    }
    CHECK(wipes().empty());
}
