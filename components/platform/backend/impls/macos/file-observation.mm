/**
 * @file file-observation.mm
 * @brief Wakes filesystem watches when macOS delivers FSEvents notifications.
 */

#include "../../files/file-watch-native.h"

#if defined(NXR_PLATFORM_HAS_FILE_WATCH)

#import <CoreServices/CoreServices.h>
#import <Foundation/Foundation.h>

#include <utility>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Owns an FSEvents stream and the serial dispatch queue used by its callbacks.
 */
struct FileObservation {
    // The callback context points into this object until the serial queue has drained.
    SignalStatus     signal_;
    dispatch_queue_t queue_ =
        dispatch_queue_create("nxr.platform.file-events", DISPATCH_QUEUE_SERIAL);
    FSEventStreamRef stream_  = nullptr;
    bool             started_ = false;

    /**
     * @brief Stops and drains native delivery before releasing the callback context.
     */
    ~FileObservation() {
        if (stream_) {
            if (started_) {
                FSEventStreamStop(stream_);
            }
            FSEventStreamInvalidate(stream_);
            // The snapshot worker destroys the stream from outside its callback queue.
            dispatch_sync(
                queue_,
                ^{
                });
            FSEventStreamRelease(stream_);
        }
    }
};

/**
 * @brief Requests one snapshot refresh for a batch of native FS events.
 * @param context Owning observation retained until the callback queue drains.
 * @param count Number of native change flags in this batch.
 * @param flags Flags identifying root changes that require a new registration.
 */
void Changed(
    ConstFSEventStreamRef,
    void*       context,
    std::size_t count,
    void*,
    const FSEventStreamEventFlags flags[],
    const FSEventStreamEventId[]) {
    const auto& observation = *static_cast<const FileObservation*>(context);
    auto        reason      = StatusSignal::REFRESH;
    for (std::size_t index = 0; index < count; ++index) {
        if (flags[index] & kFSEventStreamEventFlagRootChanged) {
            reason = StatusSignal::SOURCE_LOST;
            break;
        }
    }
    try {
        observation.signal_(reason);
    } catch (...) {
        // Native callbacks cannot propagate C++ exceptions into FSEvents.
    }
}

}  // namespace

/**
 * @brief Opens a live FSEvents stream rooted at the selected directory.
 * @param directory Existing path used as the native subtree root.
 * @param recursive Requested scope filtered by the snapshot worker. FSEvents covers the subtree.
 * @param maxEntries Snapshot budget. FSEvents registers one stream for the whole scope.
 * @param signal Worker wake callback invoked for native changes.
 * @param stop Cancellation checked before opening the stream.
 * @return Owning stream registration or an empty token when registration fails.
 */
std::shared_ptr<void> ObserveFileChanges(
    const std::filesystem::path& directory,
    [[maybe_unused]] bool        recursive,
    [[maybe_unused]] std::size_t maxEntries,
    SignalStatus                 signal,
    std::stop_token              stop) {
    if (stop.stop_requested()) {
        return {};
    }
    @autoreleasepool {
        const auto& path = directory.native();
        NSString*   root =
            [NSFileManager.defaultManager stringWithFileSystemRepresentation:path.c_str()
                                                                      length:path.size()];
        if (!root) {
            return {};
        }
        auto watch     = std::make_shared<FileObservation>();
        watch->signal_ = std::move(signal);
        FSEventStreamContext context{0, watch.get(), nullptr, nullptr, nullptr};
        watch->stream_ = FSEventStreamCreate(
            nullptr,
            Changed,
            &context,
            (__bridge CFArrayRef) @[ root ],
            kFSEventStreamEventIdSinceNow,
            0.05,
            kFSEventStreamCreateFlagWatchRoot | kFSEventStreamCreateFlagFileEvents |
                kFSEventStreamCreateFlagNoDefer);
        if (!watch->stream_) {
            return {};
        }
        FSEventStreamSetDispatchQueue(watch->stream_, watch->queue_);
        watch->started_ = FSEventStreamStart(watch->stream_);
        return watch->started_ ? watch : nullptr;
    }
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_FILE_WATCH
