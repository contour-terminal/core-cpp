// SPDX-License-Identifier: Apache-2.0
//
// Termination requests at a Windows console: a child in a process group of its own receives
// Ctrl-Break as an interrupt, and this process -- in another group -- is not touched by it.
//
// Wine's console semantics are not Windows': native CI decides this case.
#include <core/net/TerminationRequests.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <string>

#include <windows.h>

namespace
{
/// Closes a handle however the case leaves.
struct OwnedHandle
{
    HANDLE handle = nullptr;

    explicit OwnedHandle(HANDLE owned) noexcept: handle { owned } {}
    OwnedHandle(OwnedHandle const&) = delete;
    OwnedHandle& operator=(OwnedHandle const&) = delete;
    OwnedHandle(OwnedHandle&&) = delete;
    OwnedHandle& operator=(OwnedHandle&&) = delete;
    ~OwnedHandle()
    {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
    }
};

/// The exit code the child gives for an interrupt: TerminationRequestsChild.cpp's `Received` plus
/// `TerminationRequest::Interrupt`.
constexpr auto ChildInterrupted = DWORD { 10 };

/// Ends the child when the case cannot go on with it.
void endChild(HANDLE child)
{
    TerminateProcess(child, 1);
    WaitForSingleObject(child, 5000);
}
} // namespace

TEST_CASE("TerminationRequests.consoleCtrlBreak", "[net][termination][windows-native]")
{
    auto security = SECURITY_ATTRIBUTES { .nLength = sizeof(SECURITY_ATTRIBUTES),
                                          .lpSecurityDescriptor = nullptr,
                                          .bInheritHandle = TRUE };
    auto readRaw = HANDLE {};
    auto writeRaw = HANDLE {};
    REQUIRE(CreatePipe(&readRaw, &writeRaw, &security, 0) != 0);
    auto const readEnd = OwnedHandle { readRaw };
    auto writeEnd = OwnedHandle { writeRaw };
    REQUIRE(SetHandleInformation(readEnd.handle, HANDLE_FLAG_INHERIT, 0) != 0);

    auto path = std::string { CORE_CPP_TERMINATION_CHILD };
    std::ranges::replace(path, '/', '\\');
    auto commandLine = "\"" + path + "\"";
    auto startup = STARTUPINFOA {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = writeEnd.handle;
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    auto process = PROCESS_INFORMATION {};
    REQUIRE(CreateProcessA(nullptr,
                           commandLine.data(),
                           nullptr,
                           nullptr,
                           TRUE,
                           CREATE_NEW_PROCESS_GROUP,
                           nullptr,
                           nullptr,
                           &startup,
                           &process)
            != 0);
    auto const child = OwnedHandle { process.hProcess };
    auto const childThread = OwnedHandle { process.hThread };
    // Only the child holds the write end now, so its exit ends the read below.
    CloseHandle(writeEnd.handle);
    writeEnd.handle = nullptr;

    auto ready = std::array<char, 6> {};
    auto got = DWORD {};
    if (ReadFile(readEnd.handle, ready.data(), static_cast<DWORD>(ready.size()), &got, nullptr) == 0
        || got != ready.size())
    {
        endChild(child.handle);
        FAIL("the child did not report ready");
    }

    if (GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, process.dwProcessId) == 0)
    {
        endChild(child.handle);
        SKIP("this process has no console to send Ctrl-Break through");
    }

    REQUIRE(WaitForSingleObject(child.handle, 15000) == WAIT_OBJECT_0);
    auto exitCode = DWORD {};
    REQUIRE(GetExitCodeProcess(child.handle, &exitCode) != 0);
    CHECK(exitCode == ChildInterrupted);
}
