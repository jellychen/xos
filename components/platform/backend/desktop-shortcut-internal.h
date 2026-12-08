/**
 * @file desktop-shortcut-internal.h
 * @brief Declares native launch shortcut hooks and shared desktop filesystem validation.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_SHORTCUT_INTERNAL_H
#define NXR_PLATFORM_BACKEND_DESKTOP_SHORTCUT_INTERNAL_H

#include "backend.h"

namespace XOS::Platform::Internal {

/**
 * @brief Checks the native desktop or home screen service.
 * @param backend Backend that resolves the user's directories.
 * @return Current service availability.
 */
Availability QueryNativeDesktopShortcut(const Backend& backend);

/**
 * @brief Creates a validated launch shortcut using the platform mechanism.
 * @param backend Backend that resolves the user's directories.
 * @param options Validated name and optional local path.
 * @return Created file, accepted request, or a portable error.
 */
Result<DesktopShortcutResult> CreateNativeDesktopShortcut(
    const Backend&                backend,
    const DesktopShortcutOptions& options);

/**
 * @brief Checks whether the native backend can read named desktop shortcuts.
 * @param backend Backend that resolves the user's directories.
 * @return Current presence query availability.
 */
Availability QueryNativeDesktopShortcutPresence(const Backend& backend);

/**
 * @brief Checks a name through a filesystem or launcher that supports synchronous reads.
 * @param backend Backend that resolves the user's directories.
 * @param name Validated shortcut name.
 * @return Whether the shortcut exists or a native lookup error.
 */
Result<bool> ReadNativeDesktopShortcut(const Backend& backend, std::string_view name);

/**
 * @brief Starts a presence query on a launcher that delivers results asynchronously.
 * @param name Validated shortcut name.
 * @param completion Callback that receives the native result.
 * @return Success if accepted or an error with no completion.
 */
ActionResult RequestNativeDesktopShortcutPresence(
    std::string_view                name,
    DesktopShortcutPresenceCallback completion);

/**
 * @brief Delivers a native shortcut query result at most once.
 * @param completion Callback to invoke if it is still pending.
 * @param result Presence or lookup failure.
 */
void CompleteDesktopShortcutPresence(
    DesktopShortcutPresenceCallback& completion,
    Result<bool>                     result) noexcept;

/**
 * @brief Checks a directory entry without following links to their targets.
 * @param path Candidate desktop entry.
 * @return File status, a not-found status, or the native access error.
 */
Result<std::filesystem::file_status> ShortcutEntryStatus(const std::filesystem::path& path);

/**
 * @brief Resolves and checks the existing desktop directory.
 * @param backend Backend that resolves the user's directories.
 * @return Absolute desktop directory or an availability or access error.
 */
Result<std::filesystem::path> ResolveShortcutDesktop(const Backend& backend);

/**
 * @brief Checks that a target exists as a regular file or directory.
 * @param target Absolute target path.
 * @return Type of the resolved target or a portable filesystem error.
 */
Result<std::filesystem::file_status> CheckShortcutTarget(const std::filesystem::path& target);

/**
 * @brief Classifies filesystem failures while publishing desktop shortcuts.
 * @param error Native failure to classify.
 * @return Portable error, including an existing entry conflict.
 */
Error DesktopShortcutFileError(const std::error_code& error);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_SHORTCUT_INTERNAL_H
