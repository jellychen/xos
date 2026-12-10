/**
 * @file file-event.h
 * @brief Reports observable filesystem changes to a file watch subscriber.
 */

#ifndef NXR_PLATFORM_BACKEND_FILES_FILE_EVENT_H
#define NXR_PLATFORM_BACKEND_FILES_FILE_EVENT_H

#include "../result.h"

#include <filesystem>
#include <functional>
#include <optional>

namespace XOS::Platform {

// WinGDI exposes ERROR as a macro. Preserve it for callers of the Windows SDK.
#pragma push_macro("ERROR")
#undef ERROR

/**
 * @brief Classifies a filesystem change or a transient observation error.
 */
enum class FileEventKind {
    /**
     * @brief A path appeared inside the watched scope.
     */
    CREATED,
    /**
     * @brief An existing path's contents or detectable metadata changed.
     */
    MODIFIED,
    /**
     * @brief A previously observed path disappeared from the watched scope.
     */
    DELETED,
    /**
     * @brief Observation failed. Recoverable scan errors retain the last complete snapshot.
     */
    OBSERVATION_ERROR,
    /**
     * @brief Source-compatible spelling used by earlier clients.
     */
    ERROR = OBSERVATION_ERROR,
};

#pragma pop_macro("ERROR")

/**
 * @brief Identifies the affected path and the change observed by the watcher.
 */
struct FileEvent {
    /**
     * @brief Kind of change reported by this event.
     */
    FileEventKind kind_;
    /**
     * @brief Absolute path of the entry, or the watched root for a scan error.
     */
    std::filesystem::path path_;
    /**
     * @brief Whether the entry is a directory. Deletion uses the previous entry type.
     */
    bool is_directory_ = false;
    /**
     * @brief Diagnostic present for ERROR events.
     */
    std::optional<Error> error_;
};

/**
 * @brief Receives filesystem events serially on the subscription's worker thread.
 */
using FileWatchCallback = std::function<void(const FileEvent&)>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_FILES_FILE_EVENT_H
