/**
 * @file file-observation.cc
 * @brief Wakes filesystem watches through a Windows I/O completion port.
 */

#include "../../files/file-watch-native.h"
#include "handle.h"

#include <array>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Owns the directory, completion port and buffer for one overlapped read at a time.
 */
class FileObservation {
public:

    /**
     * @brief Opens the directory with sharing enabled so callers can rename or remove entries.
     * @param directory Existing directory to watch.
     * @param recursive Whether to include the full directory subtree.
     * @param signal Callback used to wake the shared snapshot worker.
     */
    FileObservation(const std::filesystem::path& directory, bool recursive, SignalStatus signal)
        : directory_(CreateFileW(
              directory.c_str(),
              FILE_LIST_DIRECTORY,
              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
              nullptr,
              OPEN_EXISTING,
              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
              nullptr)),
          recursive_(recursive),
          signal_(std::move(signal)) {
    }

    /**
     * @brief Cancels the read and waits for its completion before closing either handle.
     */
    ~FileObservation() {
        if (worker_.joinable()) {
            {
                std::lock_guard lock(mutex_);
                stopped_ = true;
                CancelIoEx(directory_.value_, &request_);
            }
            worker_.join();
        }
    }

    /**
     * @brief Starts reading notifications and waits until the first read can receive changes.
     * @return True when the first native request was accepted.
     * @throws std::system_error If the completion worker cannot start.
     */
    bool Start() {
        if (directory_.value_ == INVALID_HANDLE_VALUE) {
            return false;
        }
        port_.value_ = CreateIoCompletionPort(directory_.value_, nullptr, 0, 1);
        if (!port_.value_) {
            return false;
        }
        worker_ = std::thread([this] { Run(); });
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [&] { return started_.has_value(); });
        return *started_;
    }

private:

    /**
     * @brief Submits one read and drains its packet before reusing the request and buffer.
     */
    void Run() {
        // Match the names and metadata used for the shared snapshot comparison.
        constexpr DWORD kFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                  FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
                                  FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION |
                                  FILE_NOTIFY_CHANGE_SECURITY;
        while (true) {
            bool accepted;
            {
                std::lock_guard lock(mutex_);
                if (stopped_) {
                    return;
                }
                // Destruction uses the same lock to prevent a new read after cancellation.
                request_ = {};
                accepted = ReadDirectoryChangesW(
                               directory_.value_,
                               buffer_.data(),
                               static_cast<DWORD>(sizeof(buffer_)),
                               recursive_ ? TRUE : FALSE,
                               kFilter,
                               nullptr,
                               &request_,
                               nullptr) ||
                           GetLastError() == ERROR_IO_PENDING;
                if (!started_) {
                    started_ = accepted;
                    ready_.notify_one();
                    if (!accepted) {
                        // The caller can fall back immediately when the first submission fails.
                        return;
                    }
                }
            }
            if (!accepted) {
                Notify(StatusSignal::SOURCE_LOST);
                return;
            }

            // Pending reads complete through the port even when cancellation wins the race.
            DWORD       bytes     = 0;
            ULONG_PTR   key       = 0;
            OVERLAPPED* completed = nullptr;
            const BOOL  success =
                GetQueuedCompletionStatus(port_.value_, &bytes, &key, &completed, INFINITE);
            const DWORD error = success ? ERROR_SUCCESS : GetLastError();
            {
                std::lock_guard lock(mutex_);
                if (stopped_) {
                    return;
                }
            }
            if (completed != &request_ || (!success && error != ERROR_NOTIFY_ENUM_DIR)) {
                Notify(StatusSignal::SOURCE_LOST);
                return;
            }
            // A successful zero-byte packet or enumeration overflow also needs a full snapshot.
            Notify(StatusSignal::REFRESH);
        }
    }

    /**
     * @brief Requests a refresh without propagating an exception through the native worker.
     * @param signal Reason for waking the snapshot worker.
     */
    void Notify(StatusSignal signal) const noexcept {
        try {
            signal_(signal);
        } catch (...) {
            // The worker still owns the next read and must release its handles on cancellation.
        }
    }

    // The directory and port stay open until the completion worker has joined.
    Handle             directory_;
    Handle             port_;
    const bool         recursive_;
    const SignalStatus signal_;

    // DWORD alignment and a 32 KiB buffer accommodate local and remote directory providers.
    std::array<DWORD, 8192> buffer_{};
    OVERLAPPED              request_{};

    // The lock serializes submissions with cancellation by the subscription owner.
    std::mutex              mutex_;
    std::condition_variable ready_;
    std::optional<bool>     started_;
    bool                    stopped_ = false;
    std::thread             worker_;
};

}  // namespace

/**
 * @brief Starts a live Windows directory watch backed by overlapped I/O and a completion port.
 * @param directory Existing directory whose changes wake the snapshot worker.
 * @param recursive Whether to include changes to descendants.
 * @param maxEntries Snapshot budget. IOCP uses one directory handle for the whole scope.
 * @param signal Callback for a snapshot refresh or source reconnection.
 * @param stop Cancellation checked before opening the completion source.
 * @return Owning native registration or an empty token when registration fails.
 */
std::shared_ptr<void> ObserveFileChanges(
    const std::filesystem::path& directory,
    bool                         recursive,
    [[maybe_unused]] std::size_t maxEntries,
    SignalStatus                 signal,
    std::stop_token              stop) {
    if (stop.stop_requested()) {
        return {};
    }
    auto watch = std::make_shared<FileObservation>(directory, recursive, std::move(signal));
    return watch->Start() ? watch : nullptr;
}

}  // namespace XOS::Platform::Internal
