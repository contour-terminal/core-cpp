// SPDX-License-Identifier: Apache-2.0
//
// What IDescriptorFileSystem::openHostFile owes a tool that opens a path its user named, whichever
// file system is under it: every link on the path is followed, an absolute one included; nothing
// is decided but what the open itself must refuse, so a directory opens and the caller's check on
// the handle is what turns it away; and the descriptor carries Read alone.
#include <core/fs/Descriptor.hpp>
#include <core/fs/DescriptorTestSupport.hpp>
#include <core/fs/FsError.hpp>
#include <core/fs/testing/InMemoryDescriptorFileSystem.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>
#include <system_error>

using core::fs::DescriptorFlags;
using core::fs::DescriptorType;
using core::fs::FsErrorCode;
using core::fs::FsResult;
using core::fs::IDescriptor;
using core::fs::OpenFlags;
using core::fs::test::DescriptorFixture;
using core::fs::test::FixtureKind;
using core::fs::test::outcomeOf;
using core::fs::test::SymlinkSupport;
using core::fs::test::textOf;

namespace
{

/// Creates the link @p name beside the files, naming @p target verbatim, through the host: an
/// absolute target, which no `symlinkAt` makes.
/// @param fixture The fixture.
/// @param name The link's name beneath the root.
/// @param target What it names.
/// @return Whether the link exists; a native file system may refuse (Windows without the privilege).
bool hostLink(DescriptorFixture const& fixture, std::string const& name, std::filesystem::path const& target)
{
    if (fixture.kind() == FixtureKind::InMemory)
    {
        fixture.inMemory().addSymlink("root/" + name, target.generic_string());
        return true;
    }
    // Windows tells a link to a directory from one to a file; POSIX makes both alike.
    auto const named = target.is_absolute() ? target : fixture.hostDirectory() / target;
    auto error = std::error_code {};
    if (std::filesystem::is_directory(named, error))
        std::filesystem::create_directory_symlink(target, fixture.hostDirectory() / name, error);
    else
        std::filesystem::create_symlink(target, fixture.hostDirectory() / name, error);
    return !error;
}

/// @param fixture The fixture.
/// @param path The host path.
/// @param open How to open it.
/// @return What the open answered.
FsResult<std::unique_ptr<IDescriptor>> openHost(DescriptorFixture const& fixture,
                                                std::filesystem::path const& path,
                                                OpenFlags open = OpenFlags::None)
{
    return fixture.run(fixture.fileSystem().openHostFile(path, open));
}

/// @return The first 64 bytes @p descriptor reads, as text.
std::string contentOf(DescriptorFixture const& fixture, IDescriptor& descriptor)
{
    return textOf(fixture.run(descriptor.read(64, 0)).value().bytes);
}

} // namespace

TEST_CASE("host file: every link on the path is followed, an absolute one included", "[fs][contract][host]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    if (fixture.requireSymlinks() == SymlinkSupport::Unavailable)
        SKIP("this file system cannot create symbolic links");
    fixture.writeFile("data/target", "payload");
    auto const& host = fixture.hostDirectory();
    REQUIRE(hostLink(fixture, "absolute", host / "data" / "target"));
    REQUIRE(hostLink(fixture, "via", host / "data"));
    REQUIRE(hostLink(fixture, "relative", std::filesystem::path { "data" } / "target"));
    REQUIRE(hostLink(fixture, "chain", host / "absolute"));

    for (auto const* name: { "absolute", "via/target", "relative", "chain" })
    {
        INFO(name);
        auto opened = openHost(fixture, host / name);
        REQUIRE(opened.has_value());
        CHECK(fixture.run((*opened)->type()) == DescriptorType::RegularFile);
        CHECK(contentOf(fixture, **opened) == "payload");
    }
}

TEST_CASE("host file: a directory opens, and the caller's check on the handle refuses it",
          "[fs][contract][host]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    fixture.writeFile("data/target", "payload");
    auto const& host = fixture.hostDirectory();

    auto directory = openHost(fixture, host / "data");
    REQUIRE(directory.has_value());
    CHECK(fixture.run((*directory)->stat())->type == DescriptorType::Directory);
    CHECK(openHost(fixture, host / "data", OpenFlags::Directory).has_value());
    CHECK(outcomeOf(openHost(fixture, host / "data" / "target", OpenFlags::Directory))
          == FsErrorCode::NotDirectory);
}

TEST_CASE("host file: the descriptor carries Read alone", "[fs][contract][host]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    fixture.writeFile("target", "payload");

    auto opened = openHost(fixture, fixture.hostDirectory() / "target");
    REQUIRE(opened.has_value());
    CHECK((*opened)->flags() == DescriptorFlags::Read);
    CHECK(outcomeOf(fixture.run((*opened)->write(core::fs::test::bytesOf("x"), 0)))
          == FsErrorCode::NotPermitted);
    CHECK(contentOf(fixture, **opened) == "payload");
}

TEST_CASE("host file: what the open itself refuses", "[fs][contract][host]")
{
    auto fixture = DescriptorFixture::create(GENERATE(FixtureKind::InMemory, FixtureKind::Native));
    fixture.writeFile("target", "payload");
    auto const& host = fixture.hostDirectory();

    CHECK(outcomeOf(openHost(fixture, host / "missing")) == FsErrorCode::NoEntry);
    for (auto const open: { OpenFlags::Create,
                            OpenFlags::Truncate,
                            OpenFlags::Exclusive,
                            OpenFlags::Create | OpenFlags::Exclusive | OpenFlags::OwnerOnly })
        CHECK(outcomeOf(openHost(fixture, host / "target", open)) == FsErrorCode::Invalid);

    if (fixture.requireSymlinks() == SymlinkSupport::Unavailable)
        return;
    REQUIRE(hostLink(fixture, "loop", host / "loop"));
    CHECK(outcomeOf(openHost(fixture, host / "loop")) == FsErrorCode::Loop);
}

TEST_CASE("host file: the open file can be renamed and removed by another", "[fs][native][host]")
{
    auto fixture = DescriptorFixture::createNative();
    fixture.writeFile("target", "payload");
    auto const& host = fixture.hostDirectory();

    auto opened = openHost(fixture, host / "target");
    REQUIRE(opened.has_value());
    // Windows: the open shares delete, so neither the rename nor the removal is refused by it.
    auto error = std::error_code {};
    std::filesystem::rename(host / "target", host / "renamed", error);
    CHECK_FALSE(error);
    CHECK(contentOf(fixture, **opened) == "payload");
    CHECK(std::filesystem::remove(host / "renamed", error));
    CHECK_FALSE(error);
}

TEST_CASE("host file: the model resolves a path from its root", "[fs][host]")
{
    auto fixture = DescriptorFixture::createInMemory();
    fixture.writeFile("data/target", "payload");

    // `..` at the root stays there, and a path without a leading `/` starts there too.
    for (auto const* path: { "/../root/data/target", "root/data/target", "/root/data/./target" })
    {
        INFO(path);
        auto opened = openHost(fixture, path);
        REQUIRE(opened.has_value());
        CHECK(contentOf(fixture, **opened) == "payload");
    }
    CHECK(outcomeOf(openHost(fixture, "/root/data/target/")) == FsErrorCode::NotDirectory);
    CHECK(outcomeOf(openHost(fixture, "/root/data/target/below")) == FsErrorCode::NotDirectory);
    fixture.inMemory().addSymlink("root/empty", "");
    CHECK(outcomeOf(openHost(fixture, "/root/empty")) == FsErrorCode::NoEntry);
}
