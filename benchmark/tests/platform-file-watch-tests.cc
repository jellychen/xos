/**
 * @file platform-file-watch-tests.cc
 * @brief Verifies the installed file-watching API with isolated filesystem changes.
 */

#include "platform/adapter.h"
#if defined(__linux__)
#include "platform/backend/files/file-watch-native.h"
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <latch>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>
#endif

namespace {

using namespace XOS::Platform;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

/**
 * @brief Fails the current test when a required condition is false.
 * @param condition Condition to validate.
 * @param message Failure diagnostic.
 * @throws std::runtime_error If the condition is false.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Extracts the successful value from a backend result.
 * @tparam T Type of the successful result.
 * @param result Value or backend error.
 * @return The value owned by the result.
 * @throws std::runtime_error If the backend returned an error.
 */
template <class T>
T Value(Result<T> result) {
    if (const auto* error = std::get_if<Error>(&result)) {
        throw std::runtime_error(error->message_);
    }
    return std::get<T>(std::move(result));
}

/**
 * @brief Appends a byte so the test changes file size even on coarse-timestamp filesystems.
 * @param path File to create or modify.
 */
void Write(const fs::path& path) {
    std::ofstream stream(path, std::ios::app | std::ios::binary);
    stream << 'n';
    stream.close();
    Require(static_cast<bool>(stream), "Could not write the test file");
}

/**
 * @brief Cleans up the private directory used by the test.
 */
struct TemporaryDirectory {
    /**
     * @brief Absolute path to the owned test directory.
     */
    fs::path path_;

    /**
     * @brief Deletes files created for the test.
     */
    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path_, error);
    }
};

/**
 * @brief Collects events from the subscription thread so the test can wait for a specific change.
 */
class Events final {
public:

    /**
     * @brief Records a callback result and wakes the test thread.
     * @param event Filesystem event delivered by the backend.
     */
    void Record(const FileEvent& event) {
        std::lock_guard lock(mutex_);
        events_.push_back(event);
        ready_.notify_all();
    }

    /**
     * @brief Consumes an expected event after it arrives.
     * @param kind Expected event kind.
     * @param path Expected absolute path.
     * @param failure Diagnostic when the expected event does not arrive.
     * @return The first matching event.
     */
    FileEvent Take(
        FileEventKind   kind,
        const fs::path& path,
        const char*     failure = "Expected filesystem event did not arrive") {
        std::unique_lock lock(mutex_);
        auto             match = [&] {
            return std::ranges::find_if(events_, [&](const auto& event) {
                return event.kind_ == kind && event.path_ == path;
            });
        };
        if (!ready_.wait_for(lock, 4s, [&] { return match() != events_.end(); })) {
            throw std::runtime_error(
                std::string(failure) + " [" + path.filename().string() + ", " +
                std::to_string(static_cast<int>(kind)) + "]");
        }
        const auto event = match();
        auto       value = std::move(*event);
        events_.erase(event);
        return value;
    }

    /**
     * @brief Waits briefly to verify the watcher does not report a particular path.
     * @param path File or directory expected to be omitted.
     */
    void Exclude(const fs::path& path) {
        std::unique_lock lock(mutex_);
        Require(
            !ready_.wait_for(
                lock,
                200ms,
                [&] {
                    return std::ranges::any_of(
                        events_, [&](const auto& event) { return event.path_ == path; });
                }),
            "Received a filesystem event outside the active watch scope");
    }

private:

    // The callback and the test thread both access the pending event list.
    std::mutex              mutex_;
    std::condition_variable ready_;
    std::vector<FileEvent>  events_;
};

/**
 * @brief Verifies recursive traversal, directory entry events and cancellation.
 * @param system Backend being tested.
 * @param root Private test directory.
 */
void CheckRecursive(const Backend& system, const fs::path& root) {
    Events     events;
    const auto nested   = root / "nested";
    const auto file     = nested / "data";
    const auto existing = root / "baseline";
    Write(existing);
    auto watch = Value(system.WatchFiles(
        root, [&](const FileEvent& event) { events.Record(event); }, {true, 30ms}));
    fs::create_directory(nested);
    Require(events.Take(FileEventKind::CREATED, nested).is_directory_, "Directory type was lost");
    Write(file);
    Require(
        !events.Take(FileEventKind::CREATED, file).is_directory_, "File reported as a directory");
    Write(file);
    events.Take(FileEventKind::MODIFIED, file);
    events.Exclude(existing);
    fs::remove(file);
    events.Take(FileEventKind::DELETED, file);
    fs::remove(nested);
    Require(
        events.Take(FileEventKind::DELETED, nested).is_directory_,
        "Deleted directory type was lost");
    watch.Cancel();
    watch.Cancel();
    const auto cancelled = root / "after-cancel";
    Write(cancelled);
    events.Exclude(cancelled);
}

/**
 * @brief Checks the bounded baseline, oversize notification and recovery from the prior snapshot.
 * @param system Backend being tested.
 * @param root Private test directory.
 */
void CheckSnapshotLimit(const Backend& system, const fs::path& root) {
    const auto scope    = root / "bounded";
    const auto retained = scope / "retained";
    const auto extra    = scope / "extra";
    fs::create_directory(scope);
    Write(retained);
    Write(extra);
    constexpr FileWatchOptions kOptions{.recursive_ = true, .interval_ = 25ms};
    constexpr std::size_t      kEntryLimit = 2;
    Events                     events;
    const auto                 capture = [&](const FileEvent& event) { events.Record(event); };

    const auto  oversize = system.WatchFilesWithLimit(scope, capture, kOptions, kEntryLimit);
    const auto* failure  = std::get_if<Error>(&oversize);
    Require(
        failure && failure->code_ == ErrorCode::RESOURCE_EXHAUSTED, "Oversize baseline accepted");
    fs::remove(extra);
    auto watch = Value(system.WatchFilesWithLimit(scope, capture, kOptions, kEntryLimit));

    // Hold an out-of-budget tree long enough to observe failure, then recover within the same
    // watch.
    Write(extra);
    const auto scanFailure = events.Take(FileEventKind::ERROR, scope);
    Require(
        scanFailure.error_ && scanFailure.error_->code_ == ErrorCode::RESOURCE_EXHAUSTED,
        "The watch did not report its snapshot limit");
    Write(retained);
    fs::remove(extra);
    events.Take(FileEventKind::MODIFIED, retained);
    watch.Cancel();
    events.Exclude(extra);
}

/**
 * @brief Counts the benchmark process's open native handles or descriptors.
 * @return Process handle count when the native runtime provides a measurement.
 */
std::optional<std::size_t> CountOpenHandles() {
#if defined(_WIN32)
    DWORD handles = 0;
    // Some compatibility runtimes report success with zero handles despite active native objects.
    if (!GetProcessHandleCount(GetCurrentProcess(), &handles) || handles == 0) {
        return std::nullopt;
    }
    return handles;
#elif defined(__linux__)
    return static_cast<std::size_t>(
        std::distance(fs::directory_iterator("/proc/self/fd"), fs::directory_iterator{}));
#else
    return static_cast<std::size_t>(
        std::distance(fs::directory_iterator("/dev/fd"), fs::directory_iterator{}));
#endif
}

#if defined(__linux__)
/**
 * @brief Verifies that Linux closes partial recursive registrations beyond the snapshot budget.
 * @param root Private test directory.
 */
void CheckNativeTraversalLimit(const fs::path& root) {
    const auto scope = root / "native-budget";
    fs::create_directories(scope / "child");
    Write(scope / "child" / "contents");
    const auto ignore = [](Internal::StatusSignal) {};
    auto       exact  = Internal::ObserveFileChanges(scope, true, 3, ignore);
    Require(static_cast<bool>(exact), "inotify rejected a scope that fits the traversal budget");
    const auto before = CountOpenHandles();
    Require(
        !Internal::ObserveFileChanges(scope, true, 2, ignore),
        "inotify exceeded its traversal budget");
    Require(
        before && CountOpenHandles() == before,
        "A rejected inotify instance retained a descriptor");
}
#endif

/**
 * @brief Measures event delivery through repeated, overlapping watches on a populated tree.
 * @param system Backend being tested.
 * @param root Private test directory.
 * @param rounds Number of watch creation and teardown cycles.
 */
void CheckWatchChurn(const Backend& system, const fs::path& root, std::size_t rounds) {
    constexpr std::size_t kDirectories       = 8;
    constexpr std::size_t kFilesPerDirectory = 32;
    constexpr std::size_t kWatchers          = 4;
    constexpr auto        kEntries           = 2 + kDirectories * (1 + kFilesPerDirectory);
    const auto            scope              = root / "stress";
    for (std::size_t directory = 0; directory < kDirectories; ++directory) {
        const auto child = scope / std::to_string(directory);
        fs::create_directories(child);
        for (std::size_t file = 0; file < kFilesPerDirectory; ++file) {
            Write(child / std::to_string(file));
        }
    }

    // A distinct path identifies the creation written by this cycle of the benchmark.
    std::vector<double> deliveryTimes;
    deliveryTimes.reserve(rounds);
    std::optional<std::size_t> handlesAfterWarmup;
    for (std::size_t round = 0; round < rounds; ++round) {
        const auto                         path = scope / ("event-" + std::to_string(round));
        std::array<Events, kWatchers>      events;
        std::vector<FileWatchSubscription> watches;
        watches.reserve(kWatchers);
        for (auto& observer : events) {
            watches.push_back(Value(system.WatchFilesWithLimit(
                scope,
                [&observer](const FileEvent& event) { observer.Record(event); },
                {.recursive_ = true, .interval_ = 25ms},
                kEntries)));
        }
        const auto started = std::chrono::steady_clock::now();
        Write(path);
        for (auto& observer : events) {
            observer.Take(FileEventKind::CREATED, path);
        }
        deliveryTimes.push_back(
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
                .count());
        for (auto& watch : watches) {
            Require(watch.CancelAndWait(3s), "File watch failed to release its resources");
        }
        fs::remove(path);
        if (round == 0) {
            handlesAfterWarmup = CountOpenHandles();
        }
    }
    std::ranges::sort(deliveryTimes);
    const auto p95 = (deliveryTimes.size() * 95 + 99) / 100 - 1;
    const auto handlesAfterRun = CountOpenHandles();
    std::cout << "File watch churn: " << rounds << " cycles, " << kWatchers
              << " concurrent watches, delivery p95 " << deliveryTimes[p95] << " ms";
    if (handlesAfterWarmup && handlesAfterRun) {
        std::cout << ", handles " << *handlesAfterWarmup << " -> " << *handlesAfterRun;
    } else {
        std::cout << ", handle count unavailable";
    }
    std::cout << '\n';
}

/**
 * @brief Verifies a flat directory watch and a single path that disappears and reappears.
 * @param system Backend being tested.
 * @param root Private test directory.
 */
void CheckScopes(const Backend& system, const fs::path& root) {
    const auto nested = root / "flat-subdir";
    fs::create_directory(nested);
    Events flat;
    auto   directory = Value(system.WatchFiles(
        root, [&](const FileEvent& event) { flat.Record(event); }, {false, 25ms}));
    Write(nested / "ignored");
    Write(root / "direct");
    flat.Take(FileEventKind::CREATED, root / "direct");
    flat.Exclude(nested / "ignored");
    directory.Cancel();

    Events                               single;
    const auto                           file    = root / "watched";
    const auto                           sibling = root / "sibling";
    std::optional<FileWatchSubscription> watch;
    watch.emplace(Value(system.WatchFiles(
        file,
        [&](const FileEvent& event) {
            if (event.kind_ == FileEventKind::MODIFIED) {
                watch->Cancel();
            }
            single.Record(event);
        },
        {false, 25ms})));
    Write(sibling);
    Write(file);
    single.Take(FileEventKind::CREATED, file);
    fs::remove(file);
    single.Take(FileEventKind::DELETED, file);
    Write(file);
    single.Take(FileEventKind::CREATED, file);
    Write(file);
    single.Take(FileEventKind::MODIFIED, file);
    fs::remove(file);
    single.Exclude(file);
    single.Exclude(sibling);
}

/**
 * @brief Verifies that an atomic same-size replacement is detected with the old write timestamp.
 * @param system Backend being tested.
 * @param root Private test directory.
 */
void CheckReplacement(const Backend& system, const fs::path& root) {
    const auto file        = root / "replace-target";
    const auto replacement = root / "replacement";
    Write(file);
    Write(replacement);
    const auto modified = fs::last_write_time(file);
    fs::last_write_time(replacement, modified);

    Events events;
    auto   watch = Value(system.WatchFiles(
        file, [&](const FileEvent& event) { events.Record(event); }, {false, 25ms}));
    fs::rename(replacement, file);
    events.Take(FileEventKind::MODIFIED, file);
}

/**
 * @brief Verifies that a live directory watch moves to a replacement object at the same path.
 * @param system Backend being tested.
 * @param root Private test directory.
 */
void CheckRecreatedDirectory(const Backend& system, const fs::path& root) {
    const auto directory = root / "replace-dir";
    const auto old       = root / "previous-dir";
    fs::create_directory(directory);
    Events events;
    auto   watch = Value(system.WatchFiles(
        directory, [&](const FileEvent& event) { events.Record(event); }, {true, 25ms}));
    fs::rename(directory, old);
    fs::create_directory(directory);
    Require(events.Take(FileEventKind::DELETED, directory).is_directory_, "Old directory was lost");
    Require(events.Take(FileEventKind::CREATED, directory).is_directory_, "New directory was lost");

    // The replacement remains watched after the old object receives its own changes.
    const auto file = directory / "new-item";
    Write(old / "ignored");
    Write(file);
    events.Take(FileEventKind::CREATED, file);
    Write(file);
    events.Take(FileEventKind::MODIFIED, file);
    events.Exclude(directory / "ignored");
}

/**
 * @brief Verifies that replacing a directory recreates all paths in its observed subtree.
 * @param system Backend being tested.
 * @param root Private test directory.
 * @param interval Delay before rescanning without a native event.
 */
void CheckReplacedSubtree(
    const Backend&            system,
    const fs::path&           root,
    std::chrono::milliseconds interval) {
    const auto watched  = root / "subtree-watch";
    const auto live     = watched / "live";
    const auto staged   = root / "subtree-staged";
    const auto nested   = live / "data";
    const auto file     = nested / "same-name";
    const auto adjacent = watched / "live-stable" / "unchanged";
    const auto gate     = watched / "pause";
    fs::create_directories(nested);
    fs::create_directories(staged / "data");
    fs::create_directories(adjacent.parent_path());
    Write(file);
    Write(staged / "data" / file.filename());
    Write(adjacent);

    Events             events;
    std::promise<void> entered;
    std::promise<void> resume;
    auto               paused  = entered.get_future();
    const auto         release = resume.get_future().share();
    auto               watch   = Value(system.WatchFiles(
        watched,
        [&](const FileEvent& event) {
            if (event.kind_ == FileEventKind::CREATED && event.path_ == gate) {
                entered.set_value();
                release.wait();
                return;
            }
            events.Record(event);
        },
        {true, interval}));
    try {
        // Both renames must occur before the worker can observe an intermediate empty path.
        Write(gate);
        Require(paused.wait_for(4s) == std::future_status::ready, "The watcher did not pause");
        fs::rename(live, root / "subtree-retired");
        fs::rename(staged, live);
    } catch (...) {
        resume.set_value();
        throw;
    }
    resume.set_value();

    events.Take(FileEventKind::DELETED, file, "Replacing the directory must remove the old file");
    events.Take(FileEventKind::CREATED, file, "Replacing the directory must create the new file");
    events.Take(FileEventKind::DELETED, nested);
    events.Take(FileEventKind::CREATED, nested);
    events.Take(FileEventKind::DELETED, live);
    events.Take(FileEventKind::CREATED, live);
    events.Exclude(file);
    events.Exclude(adjacent);
}

/**
 * @brief Verifies that external cancellation waits for an active callback and releases its state.
 * @param system Backend being tested.
 * @param root Private test directory.
 */
void CheckConcurrentCancellation(const Backend& system, const fs::path& root) {
    const auto               file = root / "pause-callback";
    std::promise<void>       entered;
    std::promise<void>       resume;
    auto                     ready    = entered.get_future();
    const auto               release  = resume.get_future().share();
    auto                     owned    = std::make_shared<int>(0);
    const std::weak_ptr<int> lifetime = owned;
    auto                     watch    = Value(system.WatchFiles(
        file,
        [&, release, owned = std::move(owned)](const FileEvent& event) {
            if (event.kind_ == FileEventKind::CREATED) {
                ++*owned;
                entered.set_value();
                release.wait();
            }
        },
        {false, 25ms}));

    bool waited = false;
    try {
        Write(file);
        Require(ready.wait_for(4s) == std::future_status::ready, "Callback did not start");
        auto cancelled = std::async(std::launch::async, [&] { watch.Cancel(); });
        waited         = cancelled.wait_for(100ms) == std::future_status::timeout;
        resume.set_value();
        cancelled.get();
    } catch (...) {
        // A failure before cancellation must also let the callback return.
        try {
            resume.set_value();
        } catch (const std::future_error&) {
        }
        throw;
    }
    Require(waited, "Cancellation returned with an active callback");
    Require(lifetime.expired(), "Cancellation retained the callback's captured resources");
}

/**
 * @brief Verifies recursive native events before the fallback scan can run.
 * @param system Backend being tested.
 * @param root Private test directory.
 */
void CheckNativeNotifications(const Backend& system, const fs::path& root) {
    const auto nested = root / "native-nested";
    const auto file   = nested / "native-content";
    fs::create_directory(nested);
    Events events;
    auto   watch = Value(system.WatchFiles(
        root, [&](const FileEvent& event) { events.Record(event); }, {true, 30s}));
    Write(file);
    events.Take(FileEventKind::CREATED, file);
    Write(file);
    events.Take(FileEventKind::MODIFIED, file);
    fs::remove(file);
    events.Take(FileEventKind::DELETED, file);

    // A directory added after registration must also produce native child events.
    const auto added = root / "native-added";
    const auto child = added / "native-child";
    fs::create_directory(added);
    events.Take(FileEventKind::CREATED, added);
    Write(child);
    events.Take(FileEventKind::CREATED, child);
    Write(child);
    events.Take(FileEventKind::MODIFIED, child);
}

/**
 * @brief Verifies native recovery after the parent of a watched file disappears.
 * @param system Backend under test.
 * @param root Private directory containing the test tree and its replacement.
 */
void CheckRemovedParentRecovery(const Backend& system, const fs::path& root) {
    const auto branch = root / "recover-parent";
    const auto parent = branch / "intermediate";
    const auto file   = parent / "watched";
    fs::create_directories(parent);
    Write(file);
    Events events;
    auto   watch = Value(system.WatchFiles(
        file, [&](const FileEvent& event) { events.Record(event); }, {false, 30s}));
    Write(file);
    events.Take(FileEventKind::MODIFIED, file);

    fs::rename(parent, root / "retired-parent");
    fs::remove(branch);
    events.Take(FileEventKind::DELETED, file, "Losing a watched parent must remove the file");
    // Keep the parent absent long enough for the native registration to retry its old path.
    std::this_thread::sleep_for(1250ms);
    fs::create_directories(parent);
    Write(file);
    events.Take(
        FileEventKind::CREATED, file, "The watch must react to its ancestor's native events");
    Write(file);
    events.Take(FileEventKind::MODIFIED, file, "The recovered file must receive native updates");
}

/**
 * @brief Verifies two filesystem callbacks can cancel each other while both are executing.
 * @param system Backend under test.
 * @param root Private directory containing the watched files.
 */
void CheckCrossCancellation(const Backend& system, const fs::path& root) {
    const auto                           fileA = root / "cycle-a";
    const auto                           fileB = root / "cycle-b";
    std::latch                           entered(2);
    std::promise<void>                   published, doneA, doneB;
    const auto                           start  = published.get_future().share();
    auto                                 first  = doneA.get_future();
    auto                                 second = doneB.get_future();
    std::optional<FileWatchSubscription> watchA, watchB;
    const auto                           cancelOnCreate = [&](auto& other, auto& done) {
        return [&, otherWatch = &other, completion = &done](const FileEvent& event) {
            if (event.kind_ == FileEventKind::CREATED) {
                start.wait();
                entered.arrive_and_wait();
                (*otherWatch)->Cancel();
                completion->set_value();
            }
        };
    };
    watchA.emplace(Value(system.WatchFiles(fileA, cancelOnCreate(watchB, doneA), {false, 25ms})));
    watchB.emplace(Value(system.WatchFiles(fileB, cancelOnCreate(watchA, doneB), {false, 25ms})));
    published.set_value();
    Write(fileA);
    Write(fileB);
    if (first.wait_for(5s) != std::future_status::ready ||
        second.wait_for(5s) != std::future_status::ready) {
        std::cerr << "Filesystem callbacks deadlocked or did not run" << std::endl;
        std::_Exit(1);  // Unwinding one handle would wait for the other callback.
    }
    watchA->Cancel();
    watchB->Cancel();
}

}  // namespace

/**
 * @brief Runs file watch checks in a temporary directory.
 * @param argc Number of command-line arguments.
 * @param argv Optional --native for event verification or --stress plus a cycle count.
 * @return Zero on success or nonzero if a filesystem watch contract fails.
 */
int main(int argc, char** argv) {
    try {
        const auto system = CreateBackend();
        Require(
            system->Query(Capability::FILE_WATCH) == Availability::AVAILABLE,
            "Missing file watch capability");
        const auto  empty = system->WatchFiles({}, [](const FileEvent&) {});
        const auto* error = std::get_if<Error>(&empty);
        Require(
            error && error->code_ == ErrorCode::INVALID_ARGUMENT, "Empty paths must be rejected");
        const auto temp = Value(system->GetDirectory(Directory::TEMPORARY));
        const auto name =
            "nxr-file-watch-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        const auto root = temp / name;
        Require(fs::create_directory(root), "Could not create a private test directory");
        const TemporaryDirectory cleanup{root};
        if (argc == 2 && std::string_view(argv[1]) == "--native") {
            CheckNativeNotifications(*system, root);
            CheckReplacedSubtree(*system, root, 30s);
            CheckRemovedParentRecovery(*system, root);
            return 0;
        }
        if (argc >= 2 && std::string_view(argv[1]) == "--stress") {
            Require(argc <= 3, "Use --stress with at most one cycle count");
            std::size_t rounds = 12;
            if (argc == 3) {
                const std::string_view argument(argv[2]);
                const auto             end = argument.data() + argument.size();
                const auto [parsed, error] = std::from_chars(argument.data(), end, rounds);
                Require(
                    parsed == end && error == std::errc{} && rounds > 0 && rounds <= 10000,
                    "Stress rounds must be in the range 1 to 10000");
            }
            CheckWatchChurn(*system, root, rounds);
            return 0;
        }
        CheckRecursive(*system, root);
        CheckSnapshotLimit(*system, root);
#if defined(__linux__)
        CheckNativeTraversalLimit(root);
#endif
        CheckScopes(*system, root);
        CheckReplacement(*system, root);
        CheckRecreatedDirectory(*system, root);
        CheckReplacedSubtree(*system, root, 25ms);
        CheckConcurrentCancellation(*system, root);
        CheckCrossCancellation(*system, root);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
