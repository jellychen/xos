/**
 * @file file-watch-subscription.cc
 * @brief Observes filesystem changes and serializes delivery on a cancellable worker.
 */

#include "file-watch-subscription.h"
#include "../backend-internal.h"

#include <utility>

#if defined(NXR_PLATFORM_HAS_FILE_WATCH)
#include "file-snapshot.h"
#include "file-watch-native.h"
#include "../callback-context.h"
#include "common/files/util.h"

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#endif

namespace XOS::Platform {
namespace fs = std::filesystem;

#if defined(NXR_PLATFORM_HAS_FILE_WATCH)
namespace {

using Clock = std::chrono::steady_clock;
using namespace Internal;

// Limit full scans during a continuous native event stream without slowing shorter intervals.
constexpr auto kNativeRefreshDelay = std::chrono::milliseconds(40);
constexpr auto kNativeRetryDelay   = std::chrono::seconds(1);
constexpr auto kFailedRetryDelay   = std::chrono::seconds(5);
constexpr auto kBindingProbeDelay  = std::chrono::seconds(1);
// Avoid repeatedly scanning an oversized or resource-constrained directory at input-event rates.
constexpr auto kResourceRetryDelay = std::chrono::milliseconds(250);

/**
 * @brief Records the path and native identity covered by a filesystem registration.
 */
using NativeBinding = std::pair<fs::path, FileEntry>;

/**
 * @brief Converts a nonnegative delay into a representable monotonic deadline.
 * @param now Current time on the monotonic clock.
 * @param interval Delay in milliseconds.
 * @return The deadline, or the maximum time point for a delay outside the clock's range.
 */
Clock::time_point Deadline(Clock::time_point now, std::chrono::milliseconds interval) {
    const auto last = Clock::time_point::max();
    const auto room = std::chrono::duration_cast<std::chrono::milliseconds>(
        last - std::max(now, Clock::time_point{}));
    return interval > room ? last : now + interval;
}

/**
 * @brief Checks whether a snapshot path is strictly below a directory.
 * @param path Candidate child path from the snapshot.
 * @param directory Directory path whose components must match the start of the candidate.
 * @return True when the directory components match and the candidate has another component.
 */
bool IsDescendant(const fs::path& path, const fs::path& directory) {
    const auto [prefix, child] =
        std::mismatch(directory.begin(), directory.end(), path.begin(), path.end());
    return prefix == directory.end() && child != path.end();
}

/**
 * @brief Finds the closest existing directory that can report an entry's return.
 * @param directory Preferred directory for native delivery.
 * @return A directory binding, or no binding if the path cannot be inspected.
 */
std::optional<NativeBinding> FindNativeBinding(fs::path directory) {
    while (!directory.empty()) {
        std::error_code error;
        auto            entry = ReadFileMetadata(directory, error);
        if (entry && entry->type_ == fs::file_type::symlink) {
            // An ancestor may be an alias. Bind to the identity of the opened directory.
            const auto target = fs::canonical(directory, error);
            entry             = error ? std::nullopt : ReadFileMetadata(target, error);
        }
        if (entry && entry->type_ == fs::file_type::directory) {
            return NativeBinding{std::move(directory), std::move(*entry)};
        }
        if (error && error != std::errc::no_such_file_or_directory &&
            error != std::errc::not_a_directory) {
            // An inaccessible path must keep its sampling error instead of widening the watch.
            return std::nullopt;
        }
        auto parent = directory.parent_path();
        if (parent == directory) {
            break;
        }
        directory = std::move(parent);
    }
    return std::nullopt;
}

/**
 * @brief Checks whether a native registration still covers the same filesystem object.
 * @param previous Path and directory identity before a probe.
 * @param current Path and directory identity found by the probe.
 * @return True when a registration should be rebound or stopped.
 */
bool BindingChanged(
    const std::optional<NativeBinding>& previous,
    const std::optional<NativeBinding>& current) {
    if (previous && current) {
        return previous->first != current->first || previous->second.WasReplaced(current->second);
    }
    return previous.has_value() != current.has_value();
}

}  // namespace

/**
 * @brief Separates native wakeups from serial callback delivery and cancellation.
 */
struct FileWatchSubscription::State {
    /**
     * @brief Signals the worker when a native source has activity or needs to be reattached.
     * @param registration Generation of the native binding that produced the event.
     * @param signal Reason to refresh the snapshot.
     */
    void Wake(std::uint64_t registration, StatusSignal signal) {
        std::lock_guard lock(mutex_);
        if (stop_.stop_requested() || registration != registration_) {
            return;
        }
        source_lost_ |= signal == StatusSignal::SOURCE_LOST;
        if (!std::exchange(pending_, true)) {
            ready_.notify_all();
        }
    }

    /**
     * @brief Invalidates pending and future notifications from a retired native binding.
     */
    void RetireSource() {
        std::lock_guard lock(mutex_);
        ++registration_;
        pending_ = source_lost_ = false;
    }

    /**
     * @brief Attaches a native source with its own notification generation.
     * @param directory Native directory to observe.
     * @param recursive Whether the registration includes its descendants.
     * @param maxEntries Maximum entries checked by a provider that traverses the tree.
     * @param weak Weak reference to the worker receiving notifications.
     * @return Active registration or an empty token for sampling.
     */
    std::shared_ptr<void> StartSource(
        const fs::path&             directory,
        bool                        recursive,
        std::size_t                 maxEntries,
        const std::weak_ptr<State>& weak) {
        std::uint64_t registration;
        {
            std::lock_guard lock(mutex_);
            if (stop_.stop_requested()) {
                return {};
            }
            registration = ++registration_;
        }
        try {
            auto source = ObserveFileChanges(
                directory,
                recursive,
                maxEntries,
                [weak, registration](StatusSignal signal) {
                    if (const auto active = weak.lock()) {
                        active->Wake(registration, signal);
                    }
                },
                stop_.get_token());
            if (source) {
                return source;
            }
        } catch (...) {
            /*
             * Native registration is optional. Keep sampling and retry the provider later.
             */
        }
        // A provider can queue a callback before reporting a failed registration.
        RetireSource();
        return {};
    }

    /**
     * @brief Delivers one event without holding the worker's mutex.
     * @param callback Application callback owned by the worker.
     * @param event Change to report.
     * @return False when the watch has been cancelled.
     */
    bool Deliver(const FileWatchCallback& callback, const FileEvent& event) {
        if (stop_.stop_requested()) {
            return false;
        }
        try {
            const CallbackContext context;
            callback(event);
        } catch (...) {
            // An application exception must not cancel the remaining filesystem events.
        }
        return !stop_.stop_requested();
    }

    /**
     * @brief Compares complete snapshots without interpreting a rename as an in-place edit.
     * @param before Previously observed snapshot.
     * @param after Newly observed snapshot.
     * @param callback Application callback owned by the worker.
     * @return False if cancellation interrupted delivery.
     */
    bool
    Diff(const FileSnapshot& before, const FileSnapshot& after, const FileWatchCallback& callback) {
        const auto report = [&](FileEventKind kind, const FileSnapshot::value_type& item) {
            return Deliver(
                callback,
                {kind, item.first, item.second.type_ == fs::file_type::directory, std::nullopt});
        };
        const auto reportSubtree = [&](FileEventKind                 kind,
                                       FileSnapshot::const_iterator& item,
                                       FileSnapshot::const_iterator  end) {
            // Path ordering keeps every descendant immediately after the subtree root.
            const auto& root = item->first;
            do {
                if (!report(kind, *item++)) {
                    return false;
                }
            } while (item != end && IsDescendant(item->first, root));
            return true;
        };
        auto oldItem = before.begin();
        auto newItem = after.begin();
        while (oldItem != before.end() || newItem != after.end()) {
            if (stop_.stop_requested()) {
                return false;
            }
            if (newItem == after.end() ||
                (oldItem != before.end() && oldItem->first < newItem->first)) {
                if (!report(FileEventKind::DELETED, *oldItem++)) {
                    return false;
                }
            } else if (oldItem == before.end() || newItem->first < oldItem->first) {
                if (!report(FileEventKind::CREATED, *newItem++)) {
                    return false;
                }
            } else {
                const auto& oldEntry = oldItem->second;
                const auto& newEntry = newItem->second;
                if (oldEntry.type_ != newEntry.type_ ||
                    (oldEntry.type_ == fs::file_type::directory &&
                     oldEntry.WasReplaced(newEntry))) {
                    // Rebuild the visible subtree after its directory entry was replaced.
                    if (!reportSubtree(FileEventKind::DELETED, oldItem, before.end()) ||
                        !reportSubtree(FileEventKind::CREATED, newItem, after.end())) {
                        return false;
                    }
                    continue;
                } else if (
                    newEntry.ChangedFrom(oldEntry) && !report(FileEventKind::MODIFIED, *newItem)) {
                    return false;
                }
                ++oldItem;
                ++newItem;
            }
        }
        return true;
    }

    /**
     * @brief Runs the native source and scanner, then releases them before notifying cancellation.
     * @param root Absolute watch path established before the worker started.
     * @param options Directory scope and wait interval.
     * @param maxSnapshotEntries Maximum number of entries in each snapshot, or zero for unlimited.
     * @param previous Initial baseline. Existing entries are not replayed as creations.
     * @param callback Application callback released before the worker finishes.
     * @param weak Weak reference used in native callbacks.
     */
    void Run(
        const fs::path&             root,
        FileWatchOptions            options,
        std::size_t                 maxSnapshotEntries,
        FileSnapshot                previous,
        FileWatchCallback&          callback,
        const std::weak_ptr<State>& weak) {
        {
            std::lock_guard lock(mutex_);
            worker_ = std::this_thread::get_id();
        }
        try {
            Observe(root, options, maxSnapshotEntries, std::move(previous), callback, weak);
        } catch (...) {
            try {
                Deliver(
                    callback,
                    {
                        FileEventKind::ERROR,
                        root,
                        false,
                        Error{
                              ErrorCode::SYSTEM_ERROR, "The filesystem watch stopped unexpectedly"}
                });
            } catch (...) {
                // Preserve shutdown even when there are insufficient resources to report a failure.
            }
        }
        {
            const CallbackContext context;
            callback = {};
        }
        std::lock_guard lock(mutex_);
        finished_ = true;
        ready_.notify_all();
    }

    /**
     * @brief Reconciles current state after a native wakeup or periodic deadline.
     * @param root Absolute watched path.
     * @param options Directory scope and wait interval.
     * @param maxSnapshotEntries Maximum number of entries in each snapshot, or zero for unlimited.
     * @param previous Last complete snapshot, initially the baseline.
     * @param callback Application callback receiving changes in scan order.
     * @param weak Weak reference used in native callbacks.
     */
    void Observe(
        const fs::path&             root,
        FileWatchOptions            options,
        std::size_t                 maxSnapshotEntries,
        FileSnapshot                previous,
        const FileWatchCallback&    callback,
        const std::weak_ptr<State>& weak) {
        const auto                   never = Clock::time_point::max();
        std::shared_ptr<void>        native;
        std::optional<Error>         lastError;
        std::optional<NativeBinding> binding;
        auto                         retryAt         = Clock::now();
        auto                         scanAt          = retryAt;
        auto                         nativeNotBefore = retryAt;
        auto                         probeAt         = never;
        // Keep the last complete scan and reuse the other buffer for the next read.
        FileSnapshot after;
        while (true) {
            bool notified;
            bool sourceLost;
            {
                std::unique_lock lock(mutex_);
                while (!stop_.stop_requested()) {
                    const auto due = std::min(
                        {scanAt,
                         probeAt,
                         native ? never : retryAt,
                         pending_ ? nativeNotBefore : never});
                    if (Clock::now() >= due) {
                        break;
                    }
                    if (due == never) {
                        ready_.wait(lock);
                    } else {
                        ready_.wait_until(lock, due);
                    }
                }
                if (stop_.stop_requested()) {
                    return;
                }
                // A metadata probe can wake before the scan's backoff expires.
                const auto now     = Clock::now();
                const bool scanDue = now >= nativeNotBefore || now >= scanAt;
                notified           = scanDue && std::exchange(pending_, false);
                sourceLost         = scanDue && std::exchange(source_lost_, false);
            }

            const bool isDirectory =
                !previous.empty() && previous.front().second.type_ == fs::file_type::directory;
            const auto desired = isDirectory ? root : root.parent_path();
            const auto now     = Clock::now();
            bool       rebound = false;
            if (sourceLost || now >= probeAt || (!native && now >= retryAt) ||
                (notified && binding && binding->first != desired)) {
                auto       next    = FindNativeBinding(desired);
                const bool changed = BindingChanged(binding, next);
                if (changed || sourceLost) {
                    RetireSource();
                    native.reset();
                }
                if (changed) {
                    retryAt = now;
                }
                binding = std::move(next);
                if (!native && now >= retryAt) {
                    if (binding) {
                        const auto& directory = binding->first;
                        native                = StartSource(
                            directory,
                            directory == desired && isDirectory && options.recursive_,
                            maxSnapshotEntries,
                            weak);
                    }
                    retryAt = Clock::now() + (native ? kNativeRetryDelay : kFailedRetryDelay);
                    rebound = static_cast<bool>(native);
                }
                rebound = rebound || changed;
                probeAt = native ? Clock::now() + kBindingProbeDelay : never;
            }

            // A stable anchor probe only checks metadata, leaving the sampling cadence intact.
            if (!notified && !rebound && Clock::now() < scanAt) {
                continue;
            }

            auto current = GuardNativeResult([&] {
                after.reserve(previous.size());
                return ReadFileSnapshot(
                    root, options.recursive_, after, maxSnapshotEntries, stop_.get_token());
            });
            if (stop_.stop_requested()) {
                return;
            }
            nativeNotBefore =
                Deadline(Clock::now(), std::min(options.interval_, kNativeRefreshDelay));
            auto scanInterval = options.interval_;
            if (auto* error = std::get_if<Error>(&current)) {
                after.clear();
                if (error->code_ == ErrorCode::RESOURCE_EXHAUSTED) {
                    nativeNotBefore = Deadline(Clock::now(), kResourceRetryDelay);
                    scanInterval    = std::max(scanInterval, kResourceRetryDelay);
                }
                if (lastError != *error &&
                    !Deliver(callback, {FileEventKind::ERROR, root, false, *error})) {
                    return;
                }
                lastError = std::move(*error);
            } else {
                if (!Diff(previous, after, callback)) {
                    return;
                }
                // Rebind when the path changes scope or points to a replacement directory.
                const bool hasDirectory =
                    !after.empty() && after.front().second.type_ == fs::file_type::directory;
                const bool replaced = isDirectory && hasDirectory &&
                                      previous.front().second.WasReplaced(after.front().second);
                previous.swap(after);
                after.clear();
                lastError.reset();
                if (isDirectory != hasDirectory || replaced) {
                    RetireSource();
                    native.reset();
                    binding.reset();
                    retryAt = Clock::now();
                    scanAt  = retryAt;
                    probeAt = never;
                    continue;
                }
            }
            scanAt = Deadline(Clock::now(), scanInterval);
        }
    }

    // Cancellation is visible during a scan. The mutex protects worker identity and lifecycle.
    std::mutex              mutex_;
    std::condition_variable ready_;
    std::stop_source        stop_;
    std::thread::id         worker_;
    std::uint64_t           registration_ = 0;
    bool                    finished_     = false;
    bool                    pending_      = false;
    bool                    source_lost_  = false;
};
#endif  // NXR_PLATFORM_HAS_FILE_WATCH

/**
 * @brief Retains the same state used by the filesystem worker.
 * @param state Shared cancellation and wake state.
 */
FileWatchSubscription::FileWatchSubscription(std::shared_ptr<State> state)
    : state_(std::move(state)) {
}

/**
 * @brief Stops callback delivery before releasing the handle.
 */
FileWatchSubscription::~FileWatchSubscription() {
    Cancel();
}

/**
 * @brief Transfers the handle while keeping its worker bound to the same state.
 * @param other Subscription to transfer.
 */
FileWatchSubscription::FileWatchSubscription(FileWatchSubscription&& other) noexcept = default;

/**
 * @brief Stops this watch and takes ownership of another.
 * @param other Subscription to transfer.
 * @return The destination handle.
 */
FileWatchSubscription& FileWatchSubscription::operator=(FileWatchSubscription&& other) noexcept {
    if (this != &other) {
        Cancel();
        state_ = std::move(other.state_);
    }
    return *this;
}

/**
 * @brief Requests shutdown and waits for another worker to release its resources.
 */
void FileWatchSubscription::Cancel() noexcept {
    (void)CancelAndWait(std::chrono::milliseconds::max());
}

/**
 * @brief Stops observation and waits for the callback and native registration to be released.
 * @param timeout Maximum time to wait, or milliseconds::max() for an unbounded wait.
 * @return True when cleanup finished or the handle is empty.
 */
bool FileWatchSubscription::CancelAndWait(
    [[maybe_unused]] std::chrono::milliseconds timeout) noexcept {
#if defined(NXR_PLATFORM_HAS_FILE_WATCH)
    const auto state = state_;
    if (!state) {
        return true;
    }
    const auto until = Deadline(Clock::now(), std::max(timeout, std::chrono::milliseconds::zero()));
    {
        // A native stop callback may synchronously signal or cancel the same watch.
        const Internal::CallbackContext context;
        state->stop_.request_stop();
    }
    std::unique_lock lock(state->mutex_);
    state->ready_.notify_all();
    if (state->finished_ || state->worker_ == std::this_thread::get_id() ||
        Internal::CallbackContext::Active() || timeout <= std::chrono::milliseconds::zero()) {
        return state->finished_;
    }
    const auto finished = [&] { return state->finished_; };
    if (until == Clock::time_point::max()) {
        state->ready_.wait(lock, finished);
        return true;
    }
    return state->ready_.wait_until(lock, until, finished);
#else
    return true;
#endif
}

/**
 * @brief Reads a baseline and starts watching the requested file or directory.
 * @param path Existing path or a missing path in an accessible directory.
 * @param callback Called with subsequent changes on the watcher thread.
 * @param options Directory recursion and sampling interval.
 * @return Owning subscription or an error starting observation.
 */
Result<FileWatchSubscription> Backend::WatchFiles(
    const fs::path&   path,
    FileWatchCallback callback,
    FileWatchOptions  options) const {
    return WatchFilesWithLimit(path, std::move(callback), options, 0);
}

/**
 * @brief Starts a file watch that can reject a snapshot exceeding its entry limit.
 * @param path Existing path or a missing path in an accessible directory.
 * @param callback Called with subsequent changes and scan errors on the watcher thread.
 * @param options Directory recursion and sampling interval.
 * @param maxSnapshotEntries Maximum stored entries including the root, or zero for unlimited.
 * @return Owning subscription or an error starting observation.
 */
Result<FileWatchSubscription> Backend::WatchFilesWithLimit(
    [[maybe_unused]] const fs::path&   path,
    [[maybe_unused]] FileWatchCallback callback,
    [[maybe_unused]] FileWatchOptions  options,
    [[maybe_unused]] std::size_t       maxSnapshotEntries) const {
#if defined(NXR_PLATFORM_HAS_FILE_WATCH)
    if (!XOS::Common::IsValidFilePath(path) || !callback ||
        options.interval_ <= std::chrono::milliseconds::zero()) {
        return Error{
            ErrorCode::INVALID_ARGUMENT,
            "A valid watch path, callback and positive interval are required"};
    }
    return GuardNativeResult([&]() -> Result<FileWatchSubscription> {
        std::error_code error;
        auto            root = fs::absolute(path, error);
        if (error) {
            return FileError(error);
        }
        while (!root.has_filename() && root != root.root_path()) {
            root = root.parent_path();
        }
        FileSnapshot baseline;
        auto initial = ReadFileSnapshot(root, options.recursive_, baseline, maxSnapshotEntries);
        if (auto* failure = std::get_if<Error>(&initial)) {
            return std::move(*failure);
        }
        if (baseline.empty() && !fs::is_directory(root.parent_path(), error)) {
            return error ? FileError(error)
                         : Unavailable("The parent directory of the watch path is unavailable");
        }

        auto state = std::make_shared<FileWatchSubscription::State>();
        std::thread([state,
                     root = std::move(root),
                     options,
                     maxSnapshotEntries,
                     baseline = std::move(baseline),
                     callback = std::move(callback)]() mutable {
            state->Run(
                root,
                options,
                maxSnapshotEntries,
                std::move(baseline),
                callback,
                std::weak_ptr(state));
        }).detach();
        return FileWatchSubscription(std::move(state));
    });
#else
    return Internal::Unsupported();
#endif
}

}  // namespace XOS::Platform
