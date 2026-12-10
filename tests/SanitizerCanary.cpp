// SPDX-License-Identifier: Apache-2.0
//
// Does one thing a sanitizer must stop, named by the first argument, and must be seen to be STOPPED there by
// that sanitizer's own report (core-cpp#146). A sanitizer leg -- clang-asan-ubsan, clang-tsan, cl-debug-asan
// -- whose flag went missing (a preset edit, a toolchain-table row) would otherwise stay green while checking
// nothing. tests/CMakeLists.txt registers one mode per sanitizer CORE_CPP_SANITIZERS names, accepts it only
// on the sanitizer's diagnostic (PASS_REGULAR_EXPRESSION), never on an exit code, and refuses the line this
// program prints when the bad operation RETURNED.

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <print>
#include <ranges>
#include <span>
#include <string_view>
#include <thread>

namespace
{

/// Reads one element past the end of a heap array: AddressSanitizer's heap-buffer-overflow.
/// @return The value read, so that the read is not removed.
int heapBufferOverflow()
{
    auto const values = std::make_unique<int[]>(4);
    auto volatile index = std::size_t { 4 };
    return values[index];
}

/// Adds one to INT_MAX: UndefinedBehaviorSanitizer's signed integer overflow.
/// @return The sum, so that the addition is not removed.
int signedOverflow()
{
    auto volatile largest = INT_MAX;
    return largest + 1;
}

/// Two threads increment one plain int with no synchronization: ThreadSanitizer's data race.
/// @return The count, so that the increments are not removed.
int dataRace()
{
    auto count = 0;
    auto const increment = [&count] {
        for ([[maybe_unused]] auto const step: std::views::iota(0, 1000))
            ++count;
    };
    auto first = std::thread { increment };
    auto second = std::thread { increment };
    first.join();
    second.join();
    return count;
}

/// One mode: its name on the command line and what it does.
struct CanaryRow
{
    std::string_view mode; ///< The first argument that selects it.
    int (*run)();          ///< Does the thing its sanitizer must stop.
};

constexpr auto CanaryTable = std::to_array<CanaryRow>({
    { .mode = "heap-buffer-overflow", .run = &heapBufferOverflow },
    { .mode = "signed-overflow", .run = &signedOverflow },
    { .mode = "data-race", .run = &dataRace },
});

} // namespace

int main(int argc, char** argv)
{
    auto const arguments = std::span { argv, static_cast<std::size_t>(argc) };
    if (arguments.size() != 2)
    {
        std::println(stderr, "usage: core-cpp-sanitizer-canary <mode>");
        return 2;
    }
    auto const mode = std::string_view { arguments[1] };
    auto const row = std::ranges::find(CanaryTable, mode, &CanaryRow::mode);
    if (row == CanaryTable.end())
    {
        std::println(stderr, "sanitizer-canary: unknown mode '{}'", mode);
        return 2;
    }
    auto const result = row->run();
    std::println("sanitizer-canary: {} returned {}, no sanitizer stopped it", mode, result);
    return 1;
}
