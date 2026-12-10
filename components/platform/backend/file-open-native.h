/**
 * @file file-open-native.h
 * @brief Declares the operating-system bindings for explicit file handler selection.
 */

#ifndef NXR_PLATFORM_BACKEND_FILE_OPEN_NATIVE_H
#define NXR_PLATFORM_BACKEND_FILE_OPEN_NATIVE_H

#include "desktop/file-open-options.h"
#include "result.h"

#include <filesystem>

namespace XOS::Platform::Internal {

/**
 * @brief Checks whether the native provider can use the requested handler selection mode.
 * @param mode Explicit application or system chooser mode.
 * @return Current native availability. A particular application is resolved during dispatch.
 */
[[nodiscard]] Availability QueryNativeFileOpen(FileOpenMode mode);

/**
 * @brief Opens a local file through the requested system handler.
 * @param path Validated absolute path to an existing regular file.
 * @param options Validated explicit application or system chooser request.
 * @return Success when the native request is accepted, or a portable error.
 */
[[nodiscard]] ActionResult OpenNativeFile(
    const std::filesystem::path& path,
    const FileOpenOptions&       options);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_FILE_OPEN_NATIVE_H
