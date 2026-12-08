/**
 * @file file-watch-native.h
 * @brief Declares platform-specific filesystem watch wakeups.
 */

#ifndef NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_NATIVE_H
#define NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_NATIVE_H

#include "../native-observation.h"

#include <cstddef>
#include <filesystem>
#include <stop_token>

namespace XOS::Platform::Internal {

#if defined(NXR_PLATFORM_HAS_FILE_WATCH)
/**
 * @brief Starts native notifications for an existing watch directory.
 * @param directory Directory whose changes should wake the filesystem worker.
 * @param recursive Whether to request native subtree notifications when available.
 * @param maxEntries Limit for providers that traverse the directory tree, including the root.
 * Zero leaves traversal unrestricted.
 * @param signal Callback that requests a snapshot refresh or reconnection.
 * @param stop Cancellation checked during registration. Stop callbacks must return promptly
 * because they run synchronously on the thread requesting cancellation.
 * @return Owning subscription token or an empty token if sampling is needed.
 */
[[nodiscard]] std::shared_ptr<void> ObserveFileChanges(
    const std::filesystem::path& directory,
    bool                         recursive,
    std::size_t                  maxEntries,
    SignalStatus                 signal,
    std::stop_token              stop = {});
#endif

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_FILES_FILE_WATCH_NATIVE_H
