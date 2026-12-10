// SPDX-License-Identifier: Apache-2.0
#include <core/Utils.hpp>
#include <core/testing/ScopedTempDir.hpp>

#include <catch2/catch_test_macros.hpp>

#include <sys/stat.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include <fcntl.h>
#include <unistd.h>

namespace
{
/// Ignores SIGPIPE while it lives, and restores the disposition there was before. A thread's signal
/// mask does not keep SIGPIPE from the process on every system (macOS delivers it anyway).
class IgnoredSigpipe
{
  public:
    IgnoredSigpipe() noexcept
    {
        struct sigaction ignore {};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);
        ::sigaction(SIGPIPE, &ignore, &_previous);
    }
    IgnoredSigpipe(IgnoredSigpipe const&) = delete;
    IgnoredSigpipe(IgnoredSigpipe&&) = delete;
    IgnoredSigpipe& operator=(IgnoredSigpipe const&) = delete;
    IgnoredSigpipe& operator=(IgnoredSigpipe&&) = delete;
    ~IgnoredSigpipe() { ::sigaction(SIGPIPE, &_previous, nullptr); }

  private:
    struct sigaction _previous {};
};
} // namespace

TEST_CASE("utils.readFileAsString reads a file whose size is not known in advance", "[base][utils]")
{
    // A FIFO reports a size of 0, as /proc and /sys files and character devices do: the bytes are
    // made when they are read. readFileAsString() read file_size() bytes, so it returned nothing
    // for every one of them, and gave no sign of it (core-cpp#72).
    using namespace std::string_view_literals;
    auto const tmp = core::testing::ScopedTempDir { "core-cpp-utils-fifo" };
    auto const fifo = tmp / "fifo";
    if (::mkfifo(fifo.c_str(), 0600) != 0)
        SKIP("mkfifo refused: " + std::error_code { errno, std::generic_category() }.message());

    auto const content = "200\nthe bytes of a file whose size is 0\n"sv;
    // The writer's open blocks until a reader opens the FIFO, and its close ends the reader's stream.
    // A reader that stops early leaves it writing into a pipe nobody reads: with SIGPIPE ignored for
    // the test, that is a failed write rather than the end of the test binary.
    auto written = std::atomic<bool> { false };
    auto const ignorePipe = IgnoredSigpipe {};
    auto writer = std::thread { [&] {
        {
            auto out = std::ofstream { fifo, std::ios::binary };
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
        }
        written.store(true);
    } };
    auto const contents = core::readFileAsString(fifo);
    // A reader that gave up early leaves the writer waiting in its open() for a reader, or about to:
    // it is let through by readers that open without waiting and close at once, until it is done.
    // After a whole read it is done already, and nothing is opened.
    while (!written.load())
    {
        if (auto const drain = ::open(fifo.c_str(), O_RDONLY | O_NONBLOCK); drain >= 0)
            ::close(drain);
        std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
    }
    writer.join();
    CHECK(contents == content);
}
