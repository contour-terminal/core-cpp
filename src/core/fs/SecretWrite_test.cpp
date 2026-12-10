// SPDX-License-Identifier: Apache-2.0
//
// `writeSecret` and `appendSecret` take their bytes as a `SecretBytes`, and the copy it owns is
// wiped on every path the call can take: written, refused, stopped before it ran, stopped after it
// hopped (where it is wiped as the write returns, on the blocking executor), and abandoned before it
// started (core-cpp#107). SecretWriteMemory_test.cpp holds that no other copy is left behind. Each case hands
// the call a secret whose wipe is a recorder, which keeps what the buffer held, wipes it with secureZero and
// keeps what it holds afterwards; the buffer it is handed must be the very one the secret was copied into.
#include <core/ConstantTime.hpp>
#include <core/SecretBytes.hpp>
#include <core/async/Cancellation.hpp>
#include <core/async/StopToken.hpp>
#include <core/async/Task.hpp>
#include <core/fs/Descriptor.hpp>
#include <core/fs/DescriptorTestSupport.hpp>
#include <core/fs/FsError.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using core::SecretBytes;
using core::async::OperationCancelled;
using core::async::StopSource;
using core::async::Task;
using core::fs::DescriptorFlags;
using core::fs::FsError;
using core::fs::FsErrorCode;
using core::fs::FsResult;
using core::fs::IDescriptor;
using core::fs::OpenFlags;
using core::fs::SymlinkPolicy;
using core::fs::test::DescriptorFixture;
using core::fs::test::FixtureKind;
using core::fs::test::outcomeOf;
using core::fs::test::secretOf;
using core::fs::test::textOf;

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

constexpr auto Key = std::string_view { "mac-key" };

/// Holds that exactly one wipe was made since the case cleared the record: of the buffer at
/// @p address, which held the key, and which held only zeroes afterwards.
void requireKeyWipedOnce(std::byte const* address)
{
    REQUIRE(wipes().size() == 1);
    auto const& wipe = wipes().front();
    CHECK(wipe.address == address);
    CHECK(textOf(wipe.before) == Key);
    CHECK(wipe.after.size() == Key.size());
    CHECK(std::ranges::all_of(wipe.after, [](std::byte value) { return value == std::byte { 0 }; }));
}

/// @return `name` beneath @p fixture's root, created empty and open with @p flags.
std::unique_ptr<IDescriptor> createFile(DescriptorFixture const& fixture,
                                        std::string name,
                                        DescriptorFlags flags)
{
    fixture.createFile(name, "");
    auto file =
        fixture.run(fixture.root().openAt(SymlinkPolicy::NoFollow, std::move(name), OpenFlags::None, flags));
    REQUIRE(file.has_value());
    return std::move(*file);
}

/// What @p fixture's `name` holds.
std::string contentOf(DescriptorFixture const& fixture, std::string name)
{
    auto file = fixture.run(fixture.root().openAt(
        SymlinkPolicy::NoFollow, std::move(name), OpenFlags::None, DescriptorFlags::Read));
    REQUIRE(file.has_value());
    auto chunk = fixture.run((*file)->read(DescriptorFixture::MaxReadChunk, 0));
    REQUIRE(chunk.has_value());
    return textOf(chunk->bytes);
}

/// The two calls that take a secret, so every case runs on both.
enum class SecretCall : std::uint8_t
{
    Write,  ///< `writeSecret(bytes, 0)`.
    Append, ///< `appendSecret(bytes)`.
};

/// @return @p call on @p file with @p secret.
Task<FsResult<std::size_t>> start(IDescriptor& file, SecretCall call, SecretBytes secret)
{
    if (call == SecretCall::Write)
        return file.writeSecret(std::move(secret), 0);
    return file.appendSecret(std::move(secret));
}

} // namespace

TEST_CASE("secret write: the bytes are written, and the copy is wiped once the call is done", "[fs][secret]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    auto const call = GENERATE(SecretCall::Write, SecretCall::Append);
    auto const file = createFile(fixture, "key", DescriptorFlags::Read | DescriptorFlags::Write);
    wipes().clear();

    auto secret = secretOf(Key, &recordingWipe);
    auto const* address = secret.data();
    auto const written = fixture.run(start(*file, call, std::move(secret)));
    CHECK(written == Key.size());

    requireKeyWipedOnce(address);
    CHECK(contentOf(fixture, "key") == Key);
}

TEST_CASE("secret write: a refused call still wipes the copy", "[fs][secret]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    auto const call = GENERATE(SecretCall::Write, SecretCall::Append);
    auto const file = createFile(fixture, "key", DescriptorFlags::Read);
    wipes().clear();

    auto secret = secretOf(Key, &recordingWipe);
    auto const* address = secret.data();
    auto const refused = fixture.run(start(*file, call, std::move(secret)));
    CHECK(outcomeOf(refused) == FsErrorCode::NotPermitted);

    requireKeyWipedOnce(address);
    CHECK(contentOf(fixture, "key").empty());
}

TEST_CASE("secret write: a call stopped before it ran writes nothing and wipes the copy", "[fs][secret]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    auto const call = GENERATE(SecretCall::Write, SecretCall::Append);
    auto const file = createFile(fixture, "key", DescriptorFlags::Read | DescriptorFlags::Write);
    // The setup's own closes are queued on blocking; they are not the call's.
    fixture.blocking().drain();
    fixture.home().drain();
    wipes().clear();

    auto secret = secretOf(Key, &recordingWipe);
    auto const* address = secret.data();
    {
        auto source = StopSource {};
        source.request_stop();
        auto task = start(*file, call, std::move(secret));
        task.handle().promise().setStopToken(source.get_token());
        task.handle().resume();
        REQUIRE(task.done());
        CHECK(fixture.blocking().pending() == 0);
        CHECK_THROWS_AS(std::ignore = task.result(), OperationCancelled);
    }

    requireKeyWipedOnce(address);
    CHECK(contentOf(fixture, "key").empty());
}

TEST_CASE(
    "secret write: a call stopped after the hop still writes, and drops the copy on the blocking executor",
    "[fs][secret]")
{
    // A stop that arrives once the call has hopped does not drop a write (async::offload); the copy
    // is wiped as soon as the write returns, before the call hops back, not when the task goes.
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    auto const call = GENERATE(SecretCall::Write, SecretCall::Append);
    auto const file = createFile(fixture, "key", DescriptorFlags::Read | DescriptorFlags::Write);
    // The setup's own closes are queued on blocking; they are not the call's.
    fixture.blocking().drain();
    fixture.home().drain();
    wipes().clear();

    auto secret = secretOf(Key, &recordingWipe);
    auto const* address = secret.data();
    {
        auto source = StopSource {};
        auto task = start(*file, call, std::move(secret));
        task.handle().promise().setStopToken(source.get_token());
        task.handle().resume();
        REQUIRE(fixture.blocking().pending() == 1);
        source.request_stop();

        fixture.blocking().drain();
        CHECK_FALSE(task.done());
        requireKeyWipedOnce(address); // on blocking, while the task still lives

        fixture.home().drain();
        REQUIRE(task.done());
        auto const written = task.result();
        CHECK(written == Key.size());
    }

    CHECK(wipes().size() == 1);
    CHECK(contentOf(fixture, "key") == Key);
}

TEST_CASE("secret write: a call abandoned before it started writes nothing and wipes the copy",
          "[fs][secret]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    auto const call = GENERATE(SecretCall::Write, SecretCall::Append);
    auto const file = createFile(fixture, "key", DescriptorFlags::Read | DescriptorFlags::Write);
    // The setup's own closes are queued on blocking; they are not the call's.
    fixture.blocking().drain();
    fixture.home().drain();
    wipes().clear();

    auto secret = secretOf(Key, &recordingWipe);
    auto const* address = secret.data();
    {
        auto const task = start(*file, call, std::move(secret));
        CHECK(wipes().empty()); // the task holds the copy until it goes
    }

    requireKeyWipedOnce(address);
    CHECK(fixture.blocking().pending() == 0);
    CHECK(contentOf(fixture, "key").empty());
}

namespace
{

/// @return A task that refuses with `Unsupported`.
template <typename T>
Task<FsResult<T>> unsupported()
{
    co_return std::unexpected { FsError {
        .code = FsErrorCode::Unsupported, .systemCode = 0, .context = {} } };
}

/// A descriptor outside core-cpp that refuses every call, a secret included: the shape of a test
/// double such as a consumer's failing descriptor. Its `writeSecret` and `appendSecret` are
/// coroutines that never look at the bytes, which their frames hold all the same.
class RefusingDescriptor final: public IDescriptor
{
  public:
    Task<FsResult<core::fs::ReadChunk>> read(std::size_t, std::uint64_t) override
    {
        return unsupported<core::fs::ReadChunk>();
    }
    Task<FsResult<std::size_t>> write(std::vector<std::byte>, std::uint64_t) override
    {
        return unsupported<std::size_t>();
    }
    Task<FsResult<std::size_t>> append(std::vector<std::byte>) override { return unsupported<std::size_t>(); }
    Task<FsResult<void>> advise(std::uint64_t, std::uint64_t, core::fs::Advice) override
    {
        return unsupported<void>();
    }
    Task<FsResult<void>> syncData() override { return unsupported<void>(); }
    Task<FsResult<void>> sync() override { return unsupported<void>(); }
    [[nodiscard]] DescriptorFlags flags() const noexcept override { return DescriptorFlags::Write; }
    Task<FsResult<core::fs::DescriptorType>> type() override
    {
        return unsupported<core::fs::DescriptorType>();
    }
    Task<FsResult<void>> setSize(std::uint64_t) override { return unsupported<void>(); }
    Task<FsResult<void>> setTimes(core::fs::NewTimestamp, core::fs::NewTimestamp) override
    {
        return unsupported<void>();
    }
    Task<FsResult<core::fs::DescriptorStat>> stat() override
    {
        return unsupported<core::fs::DescriptorStat>();
    }
    Task<FsResult<core::fs::MetadataHash>> metadataHash() override
    {
        return unsupported<core::fs::MetadataHash>();
    }
    Task<FsResult<std::unique_ptr<core::fs::IDirectoryStream>>> readDirectory() override
    {
        return unsupported<std::unique_ptr<core::fs::IDirectoryStream>>();
    }
    Task<FsResult<std::unique_ptr<IDescriptor>>> openAt(SymlinkPolicy,
                                                        std::string,
                                                        OpenFlags,
                                                        DescriptorFlags) override
    {
        return unsupported<std::unique_ptr<IDescriptor>>();
    }
    Task<FsResult<void>> createDirectoryAt(std::string, core::fs::CreationAccess) override
    {
        return unsupported<void>();
    }
    Task<FsResult<core::fs::DescriptorStat>> statAt(SymlinkPolicy, std::string) override
    {
        return unsupported<core::fs::DescriptorStat>();
    }
    Task<FsResult<void>> setTimesAt(SymlinkPolicy,
                                    std::string,
                                    core::fs::NewTimestamp,
                                    core::fs::NewTimestamp) override
    {
        return unsupported<void>();
    }
    Task<FsResult<void>> linkAt(SymlinkPolicy, std::string, IDescriptor*, std::string) override
    {
        return unsupported<void>();
    }
    Task<FsResult<std::string>> readlinkAt(std::string) override { return unsupported<std::string>(); }
    Task<FsResult<void>> removeDirectoryAt(std::string) override { return unsupported<void>(); }
    Task<FsResult<void>> renameAt(std::string, IDescriptor*, std::string) override
    {
        return unsupported<void>();
    }
    Task<FsResult<void>> symlinkAt(std::string, std::string) override { return unsupported<void>(); }
    Task<FsResult<void>> unlinkFileAt(std::string) override { return unsupported<void>(); }
    Task<FsResult<core::fs::MetadataHash>> metadataHashAt(SymlinkPolicy, std::string) override
    {
        return unsupported<core::fs::MetadataHash>();
    }
    Task<FsResult<bool>> isSameObject(IDescriptor*) override { return unsupported<bool>(); }
    Task<FsResult<std::size_t>> writeSecret(SecretBytes, std::uint64_t) override
    {
        co_return std::unexpected { FsError {
            .code = FsErrorCode::Unsupported, .systemCode = 0, .context = {} } };
    }
    Task<FsResult<std::size_t>> appendSecret(SecretBytes) override
    {
        co_return std::unexpected { FsError {
            .code = FsErrorCode::Unsupported, .systemCode = 0, .context = {} } };
    }
};

} // namespace

TEST_CASE("secret write: a descriptor that refuses the secret still wipes the copy", "[fs][secret]")
{
    auto const call = GENERATE(SecretCall::Write, SecretCall::Append);
    auto descriptor = RefusingDescriptor {};
    wipes().clear();

    auto secret = secretOf(Key, &recordingWipe);
    auto const* address = secret.data();
    {
        auto task = start(descriptor, call, std::move(secret));
        task.handle().resume();
        REQUIRE(task.done());
        CHECK(outcomeOf(task.result()) == FsErrorCode::Unsupported);
    }

    requireKeyWipedOnce(address);
}
