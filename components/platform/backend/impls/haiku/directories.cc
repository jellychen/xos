/**
 * @file directories.cc
 * @brief Shares Haiku's Tracker directory between path queries and desktop shortcuts.
 */

#include "directories.h"
#include "../../backend-internal.h"

#include <FindDirectory.h>
#include <StorageDefs.h>

namespace XOS::Platform::Internal {

/**
 * @brief Finds the actual Tracker desktop on the boot volume.
 * @return Absolute desktop directory or its failure.
 */
Result<std::filesystem::path> TrackerDesktop() {
    char       path[B_PATH_NAME_LENGTH]{};
    const auto status = find_directory(B_DESKTOP_DIRECTORY, dev_t(-1), false, path, sizeof(path));
    if (status != B_OK) {
        return FileError({status, std::generic_category()});
    }
    std::filesystem::path desktop(path);
    if (!desktop.is_absolute()) {
        return Unavailable("Tracker did not provide an absolute desktop path");
    }
    std::error_code error;
    if (!std::filesystem::is_directory(desktop, error)) {
        return error ? FileError(error)
                     : Unavailable("The Tracker desktop directory is unavailable");
    }
    return desktop;
}

}  // namespace XOS::Platform::Internal
