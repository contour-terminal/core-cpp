// SPDX-License-Identifier: Apache-2.0
#pragma once

/// @file
/// What the `[threading]` cases of every @c IDescriptorFileSystem share: two thread pools a file
/// system runs on, a way to wait for one of its tasks from a plain thread, and the workload that
/// calls one file system's shared descriptors from several threads at once, as the thread-safety
/// guarantee on @c IDescriptor allows (Isoline's cache storage is the shape it follows), and checks
/// what they left. Test-only: in no `FILE_SET`, so never installed, and it may own threads.

#include <core/async/DetachedTask.hpp>
#include <core/async/Task.hpp>
#include <core/async/ThreadPoolExecutor.hpp>
#include <core/fs/Descriptor.hpp>
#include <core/fs/DescriptorTestSupport.hpp>
#include <core/fs/FsError.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace core::fs::test
{

/// The executors a threading case's file system runs on: a pool that resumes the callers and one
/// that makes the blocking calls, so a call's caller, its blocking job and its resumption each run
/// on threads of their own. `blocking` is declared last so it is drained and joined first, as the
/// teardown rule of @c makeNativeDescriptorFileSystem asks.
struct PoolExecutors
{
    async::ThreadPoolExecutor home { 2 };     ///< Where every operation resumes.
    async::ThreadPoolExecutor blocking { 4 }; ///< Where every blocking call runs.
};

/// How long one operation of a threading case may take before the case calls it stuck: written for
/// a cold two-core runner under ThreadSanitizer, where one operation takes milliseconds.
inline constexpr auto OperationBudget = std::chrono::seconds { 60 };

/// Where a task driven from a plain thread leaves its result, shared by the waiting thread and the
/// detached coroutine that drives it, so whichever lets go last frees it.
template <typename T>
struct Completion
{
    std::mutex lock;                 ///< Guards @c value and @c failure.
    std::condition_variable settled; ///< Signalled once @c value or @c failure is set.
    std::optional<T> value;          ///< The task's result; under @c lock.
    std::exception_ptr failure;      ///< What it threw; under @c lock.
    bool isSettled = false;          ///< Whether either is set; under @c lock.
};

/// Awaits @p task and hands its result or exception to @p completion. Detached, so its frame frees
/// itself on whichever pool thread the task ends on.
template <typename T>
async::DetachedTask settleInto(async::Task<T> task, std::shared_ptr<Completion<T>> completion)
{
    auto value = std::optional<T> {};
    auto failure = std::exception_ptr {};
    try
    {
        value.emplace(co_await std::move(task));
    }
    catch (...)
    {
        failure = std::current_exception();
    }
    {
        auto const held = std::scoped_lock { completion->lock };
        completion->value = std::move(value);
        completion->failure = failure;
        completion->isSettled = true;
    }
    completion->settled.notify_all();
}

/// Drives @p task to its end from this thread, which waits for it, bounded by @c OperationBudget.
/// @param task The operation's task, created on this thread.
/// @param progress How many operations every thread of the case has completed: read before and
///        after a wait that runs out, to tell a loaded machine from a wedged pool.
/// @return The task's result; a message saying what happened where it threw or did not complete.
template <typename T>
[[nodiscard]] std::expected<T, std::string> settle(async::Task<T> task, std::atomic<std::size_t>& progress)
{
    auto completion = std::make_shared<Completion<T>>();
    auto const before = progress.load();
    settleInto(std::move(task), completion);
    auto held = std::unique_lock { completion->lock };
    if (!completion->settled.wait_for(held, OperationBudget, [&] { return completion->isSettled; }))
    {
        auto const meanwhile = progress.load() - before;
        return std::unexpected { std::format(
            "did not complete within {} s; {} other operations completed meanwhile ({})",
            OperationBudget.count(),
            meanwhile,
            meanwhile == 0 ? "nothing moved: wedged" : "the pools were still moving: loaded or starved") };
    }
    progress.fetch_add(1);
    if (completion->failure)
    {
        try
        {
            std::rethrow_exception(completion->failure);
        }
        catch (std::exception const& thrown)
        {
            return std::unexpected { std::format("threw: {}", thrown.what()) };
        }
        catch (...)
        {
            return std::unexpected { std::string { "threw something that is no std::exception" } };
        }
    }
    return std::move(*completion->value);
}

/// How many threads call the shared descriptors at once, and how many rounds each makes.
inline constexpr std::size_t ConcurrentThreads = 8; ///< Threads calling at once.
inline constexpr std::size_t ConcurrentRounds = 24; ///< Rounds each thread makes.

/// The bytes each thread owns in `slots`, written and read back at the thread's own offset.
inline constexpr std::size_t SlotBytes = 16;

/// @return The content of the file thread @p thread makes in round @p round.
[[nodiscard]] inline std::string payloadOf(std::size_t thread, std::size_t round)
{
    return std::format("thread {} round {}: concurrent use", thread, round);
}

/// @return The name of that file, in `tmp/` and then in `objects/`.
[[nodiscard]] inline std::string entryNameOf(std::size_t thread, std::size_t round)
{
    return std::format("t{:02}-r{:02}", thread, round);
}

/// @return The record thread @p thread appends to `log` in round @p round: fixed width.
[[nodiscard]] inline std::string recordOf(std::size_t thread, std::size_t round)
{
    return std::format("t{:02} r{:02}\n", thread, round);
}

/// @return What thread @p thread writes to its slot in round @p round: exactly @c SlotBytes.
[[nodiscard]] inline std::string slotOf(std::size_t thread, std::size_t round)
{
    return std::format("slot {:02} rnd {:03}\n", thread, round);
}

/// Calls one file system and its shared descriptors from @c ConcurrentThreads threads at once and
/// checks what they leave: the operations the guarantee on @c IDescriptor and
/// @c IDescriptorFileSystem allows, each thread on children of its own.
///
/// It preopens the root, and beneath it makes `objects/` and `tmp/` and the files `log` and
/// `slots`, and opens each once; those four descriptors are what every thread shares. In each round
/// a thread creates a file in `tmp/` (`openAt` with `Create | Exclusive`), writes and stats it
/// through its own descriptor, renames it into `objects/` (`renameAt`, `tmp` passing `objects` as
/// the new directory), sets its times (`setTimesAt`) and stats them back (`statAt`), opens and
/// reads it again, appends a record to `log` and writes and reads back its own slot of `slots` (the
/// same two descriptors in every thread), and creates and removes a directory of its own in
/// `objects/`; every fourth round it lists `objects/` (`readDirectory`, a stream of its own),
/// preopens the root again and asks the file system how it relates to `objects`. Each round ends by
/// unlinking the file of the round before (`unlinkFileAt`). Afterwards `log` holds every record
/// once, `slots` every thread's last slot, and `objects/` and `tmp/` nothing.
class ConcurrentUse
{
  public:
    /// @param fileSystem The file system to call.
    /// @param root An empty directory of it, in the host's terms: what @c openPreopen takes.
    ConcurrentUse(IDescriptorFileSystem& fileSystem, std::filesystem::path root):
        _fileSystem { &fileSystem }, _rootPath { std::move(root) }
    {
    }

    /// Runs the workload.
    /// @return Every problem met, each naming its thread, round and operation; empty where none was.
    [[nodiscard]] std::vector<std::string> run()
    {
        auto problems = std::vector<std::string> {};
        auto shared = setUp(problems);
        if (!shared)
            return problems;

        auto start = std::atomic<bool> { false };
        auto perThread = std::vector<std::vector<std::string>>(ConcurrentThreads);
        {
            // std::thread joined by hand: the libc++ of CI's macOS runners has no std::jthread.
            auto threads = std::vector<std::thread> {};
            threads.reserve(ConcurrentThreads);
            for (auto const thread: std::views::iota(std::size_t { 0 }, ConcurrentThreads))
                threads.emplace_back([this, &start, &shared, &perThread, thread] {
                    while (!start.load())
                        std::this_thread::yield();
                    perThread[thread] = work(*shared, thread);
                });
            start.store(true);
            for (auto& thread: threads)
                thread.join();
        }
        for (auto const& found: perThread)
            problems.insert(problems.end(), found.begin(), found.end());
        if (problems.empty())
            verify(*shared, problems);
        return problems;
    }

  private:
    /// The descriptors every thread calls.
    struct Shared
    {
        std::unique_ptr<IDescriptor> objects;
        std::unique_ptr<IDescriptor> tmp;
        std::unique_ptr<IDescriptor> log;
        std::unique_ptr<IDescriptor> slots;
    };

    /// Drives @p task to its end.
    /// @return Its result; nullopt where it threw, ran out of time or was refused, recorded in
    ///         @p problems under @p what.
    template <typename T>
        requires(!std::is_void_v<T>)
    [[nodiscard]] std::optional<T> call(std::string_view what,
                                        async::Task<FsResult<T>> task,
                                        std::vector<std::string>& problems)
    {
        auto finished = settle(std::move(task), _progress);
        if (!finished)
        {
            problems.push_back(std::format("{}: {}", what, finished.error()));
            return std::nullopt;
        }
        if (!*finished)
        {
            problems.push_back(std::format("{}: {}", what, finished->error().toString()));
            return std::nullopt;
        }
        return std::move(**finished);
    }

    /// @c call for an operation that returns nothing.
    [[nodiscard]] std::optional<std::monostate> call(std::string_view what,
                                                     async::Task<FsResult<void>> task,
                                                     std::vector<std::string>& problems)
    {
        auto finished = settle(std::move(task), _progress);
        if (!finished)
            problems.push_back(std::format("{}: {}", what, finished.error()));
        else if (!*finished)
            problems.push_back(std::format("{}: {}", what, finished->error().toString()));
        else
            return std::monostate {};
        return std::nullopt;
    }

    [[nodiscard]] std::optional<Shared> setUp(std::vector<std::string>& problems)
    {
        constexpr auto Directory = DescriptorFlags::Read | DescriptorFlags::MutateDirectory;
        constexpr auto File = DescriptorFlags::Read | DescriptorFlags::Write;
        constexpr auto Create = OpenFlags::Create | OpenFlags::Exclusive;
        auto root = call("setup: openPreopen", _fileSystem->openPreopen(_rootPath, Directory), problems);
        if (!root)
            return std::nullopt;
        for (auto const* name: { "objects", "tmp" })
            if (!call(std::format("setup: createDirectoryAt({})", name),
                      (*root)->createDirectoryAt(name, CreationAccess::Default),
                      problems))
                return std::nullopt;
        auto objects =
            call("setup: openAt(objects)",
                 (*root)->openAt(SymlinkPolicy::NoFollow, "objects", OpenFlags::Directory, Directory),
                 problems);
        auto tmp = call("setup: openAt(tmp)",
                        (*root)->openAt(SymlinkPolicy::NoFollow, "tmp", OpenFlags::Directory, Directory),
                        problems);
        auto log = call(
            "setup: openAt(log)", (*root)->openAt(SymlinkPolicy::NoFollow, "log", Create, File), problems);
        auto slots = call("setup: openAt(slots)",
                          (*root)->openAt(SymlinkPolicy::NoFollow, "slots", Create, File),
                          problems);
        if (!objects || !tmp || !log || !slots)
            return std::nullopt;
        return Shared { .objects = std::move(*objects),
                        .tmp = std::move(*tmp),
                        .log = std::move(*log),
                        .slots = std::move(*slots) };
    }

    /// @return The names a stream over @p directory reads, each with how often it came.
    [[nodiscard]] std::optional<std::map<std::string, std::size_t>> list(IDescriptor& directory,
                                                                         std::string_view what,
                                                                         std::vector<std::string>& problems)
    {
        auto stream = call(std::format("{}: readDirectory", what), directory.readDirectory(), problems);
        if (!stream)
            return std::nullopt;
        auto seen = std::map<std::string, std::size_t> {};
        while (true)
        {
            auto entry = call(std::format("{}: next", what), (*stream)->next(), problems);
            if (!entry)
                return std::nullopt;
            if (!*entry)
                return seen;
            ++seen[(*entry)->name];
        }
    }

    /// Creates the file of @p round in `tmp/`, writes @p payload to it and stats it, through a
    /// descriptor of its own that is dropped before this returns.
    /// @return Whether it did; a problem is recorded in @p problems.
    [[nodiscard]] std::optional<std::monostate> make(Shared const& shared,
                                                     std::string const& name,
                                                     std::string const& payload,
                                                     auto const& at,
                                                     std::vector<std::string>& problems)
    {
        auto file = call(at("tmp.openAt(Create | Exclusive)"),
                         shared.tmp->openAt(SymlinkPolicy::NoFollow,
                                            name,
                                            OpenFlags::Create | OpenFlags::Exclusive,
                                            DescriptorFlags::Read | DescriptorFlags::Write),
                         problems);
        if (!file)
            return std::nullopt;
        auto const written = call(at("file.write"), (*file)->write(bytesOf(payload), 0), problems);
        if (!written)
            return std::nullopt;
        auto const status = call(at("file.stat"), (*file)->stat(), problems);
        if (!status)
            return std::nullopt;
        if (*written != payload.size() || status->size != payload.size())
        {
            problems.push_back(at(
                std::format("wrote {} bytes, stat says {}, of {}", *written, status->size, payload.size())));
            return std::nullopt;
        }
        return std::monostate {};
    }

    /// Opens the file @p name in `objects/` again and reads it.
    /// @return Whether it holds @p payload; a problem is recorded in @p problems.
    [[nodiscard]] std::optional<std::monostate> readBack(Shared const& shared,
                                                         std::string const& name,
                                                         std::string const& payload,
                                                         auto const& at,
                                                         std::vector<std::string>& problems)
    {
        auto file = call(
            at("objects.openAt"),
            shared.objects->openAt(SymlinkPolicy::NoFollow, name, OpenFlags::None, DescriptorFlags::Read),
            problems);
        if (!file)
            return std::nullopt;
        auto const chunk = call(at("file.read"), (*file)->read(payload.size() + 1, 0), problems);
        if (!chunk)
            return std::nullopt;
        if (textOf(chunk->bytes) != payload || chunk->end != StreamEnd::Reached)
        {
            problems.push_back(at(std::format("read back '{}'", textOf(chunk->bytes))));
            return std::nullopt;
        }
        return std::monostate {};
    }

    /// Appends this round's record to `log`, and writes and reads back this thread's slot of `slots`.
    /// @return Whether both came out whole; a problem is recorded in @p problems.
    [[nodiscard]] std::optional<std::monostate> logAndSlot(Shared const& shared,
                                                           std::size_t thread,
                                                           std::size_t round,
                                                           auto const& at,
                                                           std::vector<std::string>& problems)
    {
        auto const record = recordOf(thread, round);
        auto const appended = call(at("log.append"), shared.log->append(bytesOf(record)), problems);
        if (!appended)
            return std::nullopt;
        auto const slot = slotOf(thread, round);
        auto const offset = static_cast<std::uint64_t>(thread) * SlotBytes;
        auto const written = call(at("slots.write"), shared.slots->write(bytesOf(slot), offset), problems);
        if (!written)
            return std::nullopt;
        auto const slotRead = call(at("slots.read"), shared.slots->read(SlotBytes, offset), problems);
        if (!slotRead)
            return std::nullopt;
        if (*appended != record.size() || *written != slot.size() || textOf(slotRead->bytes) != slot)
        {
            problems.push_back(
                at(std::format("appended {} of {} bytes, wrote {} of {}, its slot reads back '{}'",
                               *appended,
                               record.size(),
                               *written,
                               slot.size(),
                               textOf(slotRead->bytes))));
            return std::nullopt;
        }
        return std::monostate {};
    }

    /// Lists `objects/`, and preopens the root again to ask how it relates to `objects`.
    /// @return Whether this thread's two files came once each, and the relation is containment (or
    ///         `Unsupported`, where the host file system gives no stable identities); a problem is
    ///         recorded in @p problems.
    [[nodiscard]] std::optional<std::monostate> survey(Shared const& shared,
                                                       std::size_t thread,
                                                       std::size_t round,
                                                       auto const& at,
                                                       std::vector<std::string>& problems)
    {
        auto const seen = list(*shared.objects, at("objects"), problems);
        if (!seen)
            return std::nullopt;
        // This thread's entries are neither added nor removed while it lists, so each comes exactly
        // once, whatever the other threads do meanwhile.
        for (auto const& mine: { entryNameOf(thread, round - 1), entryNameOf(thread, round) })
            if (auto const found = seen->find(mine); found == seen->end() || found->second != 1)
            {
                problems.push_back(at(std::format(
                    "the listing has '{}' {} times", mine, found == seen->end() ? 0 : found->second)));
                return std::nullopt;
            }
        auto again =
            call(at("openPreopen"), _fileSystem->openPreopen(_rootPath, DescriptorFlags::Read), problems);
        if (!again)
            return std::nullopt;
        auto const relation = settle(_fileSystem->relation(**again, *shared.objects), _progress);
        if (!relation)
        {
            problems.push_back(at(std::format("relation: {}", relation.error())));
            return std::nullopt;
        }
        auto const contains = relation->has_value() && **relation == Relation::FirstContainsSecond;
        if (contains || (!relation->has_value() && relation->error().code == FsErrorCode::Unsupported))
            return std::monostate {};
        problems.push_back(at(std::format("relation: {}",
                                          *relation ? std::to_string(static_cast<int>(**relation))
                                                    : relation->error().toString())));
        return std::nullopt;
    }

    /// One thread's rounds, on @p shared and on children of its own.
    /// @return Its problems; it stops at the first.
    [[nodiscard]] std::vector<std::string> work(Shared const& shared, std::size_t thread)
    {
        auto problems = std::vector<std::string> {};
        auto& objects = *shared.objects;
        for (auto const round: std::views::iota(std::size_t { 0 }, ConcurrentRounds))
        {
            auto const name = entryNameOf(thread, round);
            auto const payload = payloadOf(thread, round);
            auto const at = [&](std::string_view what) {
                return std::format("thread {} round {}: {}", thread, round, what);
            };
            if (!make(shared, name, payload, at, problems)
                || !call(at("tmp.renameAt(objects)"), shared.tmp->renameAt(name, &objects, name), problems))
                return problems;

            auto const accessed =
                FileTime { .seconds = 1'000'000 + static_cast<std::int64_t>(thread), .nanoseconds = 0 };
            auto const modified =
                FileTime { .seconds = 2'000'000 + static_cast<std::int64_t>(round), .nanoseconds = 0 };
            if (!call(at("objects.setTimesAt"),
                      objects.setTimesAt(SymlinkPolicy::NoFollow, name, accessed, modified),
                      problems))
                return problems;
            auto const status =
                call(at("objects.statAt"), objects.statAt(SymlinkPolicy::NoFollow, name), problems);
            if (!status)
                return problems;
            if (status->type != DescriptorType::RegularFile || status->size != payload.size()
                || status->modified != modified)
            {
                problems.push_back(at("statAt does not report the file this thread made and timed"));
                return problems;
            }

            auto const directory = "d-" + name;
            if (!readBack(shared, name, payload, at, problems)
                || !logAndSlot(shared, thread, round, at, problems)
                || !call(at("objects.createDirectoryAt"),
                         objects.createDirectoryAt(directory, CreationAccess::Default),
                         problems)
                || !call(at("objects.removeDirectoryAt"), objects.removeDirectoryAt(directory), problems))
                return problems;

            if (round % 4 == 3 && !survey(shared, thread, round, at, problems))
                return problems;

            if (round > 0
                && !call(at("objects.unlinkFileAt(the round before)"),
                         objects.unlinkFileAt(entryNameOf(thread, round - 1)),
                         problems))
                return problems;
        }
        std::ignore = call(std::format("thread {}: objects.unlinkFileAt(the last round)", thread),
                           objects.unlinkFileAt(entryNameOf(thread, ConcurrentRounds - 1)),
                           problems);
        return problems;
    }

    /// Checks what the threads left, from this thread, once every one of them has joined.
    void verify(Shared const& shared, std::vector<std::string>& problems)
    {
        constexpr auto Records = ConcurrentThreads * ConcurrentRounds;
        auto const recordSize = recordOf(0, 0).size();
        auto const logSize = Records * recordSize;
        auto log = std::string {};
        for ([[maybe_unused]] auto const chunks: std::views::iota(std::size_t { 0 }, Records + 1))
        {
            auto const chunk = call("verify: log.read", shared.log->read(logSize + 1, log.size()), problems);
            if (!chunk)
                return;
            log += textOf(chunk->bytes);
            if (chunk->end == StreamEnd::Reached)
                break;
        }
        auto expected = std::multiset<std::string> {};
        for (auto const thread: std::views::iota(std::size_t { 0 }, ConcurrentThreads))
            for (auto const round: std::views::iota(std::size_t { 0 }, ConcurrentRounds))
                expected.insert(recordOf(thread, round));
        auto found = std::multiset<std::string> {};
        for (auto const record: std::views::iota(std::size_t { 0 }, log.size() / recordSize))
            found.insert(log.substr(record * recordSize, recordSize));
        if (log.size() != logSize || found != expected)
            problems.push_back(std::format(
                "log holds {} bytes, not every record once in {}: '{}'", log.size(), logSize, log));

        auto expectedSlots = std::string {};
        for (auto const thread: std::views::iota(std::size_t { 0 }, ConcurrentThreads))
            expectedSlots += slotOf(thread, ConcurrentRounds - 1);
        if (auto const slots =
                call("verify: slots.read", shared.slots->read(expectedSlots.size() + 1, 0), problems);
            slots && textOf(slots->bytes) != expectedSlots)
            problems.push_back(std::format("slots hold '{}'", textOf(slots->bytes)));

        for (auto const& [what, directory]:
             { std::pair { "objects", shared.objects.get() }, std::pair { "tmp", shared.tmp.get() } })
            if (auto const seen = list(*directory, std::format("verify: {}", what), problems);
                seen && !seen->empty())
                problems.push_back(std::format(
                    "{} still holds {} entries, '{}' among them", what, seen->size(), seen->begin()->first));
    }

    IDescriptorFileSystem* _fileSystem;
    std::filesystem::path _rootPath;
    std::atomic<std::size_t> _progress { 0 };
};

} // namespace core::fs::test
