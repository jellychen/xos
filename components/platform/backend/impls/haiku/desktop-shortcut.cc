/**
 * @file desktop-shortcut.cc
 * @brief Publishes Tracker links on the Haiku desktop.
 */

#include "../../desktop-shortcut-internal.h"
#include "../../backend-internal.h"

#include <FindDirectory.h>
#include <StorageDefs.h>
#include <image.h>

namespace XOS::Platform::Internal {
namespace {

using Path = std::filesystem::path;

/**
 * @brief Finds the actual Tracker desktop on the boot volume.
 * @return Absolute desktop directory or its failure.
 */
Result<Path> TrackerDesktop() {
    char       path[B_PATH_NAME_LENGTH]{};
    const auto status = find_directory(B_DESKTOP_DIRECTORY, dev_t(-1), false, path, sizeof(path));
    if (status != B_OK) {
        return FileError({status, std::generic_category()});
    }
    Path desktop(path);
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

/**
 * @brief Finds the main image of the current Haiku team.
 * @return Absolute executable path or an empty path on failure.
 */
Path RunningExecutable() {
    int32      cookie = 0;
    image_info image{};
    while (get_next_image_info(B_CURRENT_TEAM, &cookie, &image) == B_OK) {
        if (image.type == B_APP_IMAGE) {
            return Path(image.name);
        }
    }
    return {};
}

}  // namespace

/**
 * @brief Checks whether Tracker's desktop is currently accessible.
 * @return Current desktop availability.
 */
Availability QueryNativeDesktopShortcut(const Backend&) {
    const auto  desktop = TrackerDesktop();
    const auto* error   = std::get_if<Error>(&desktop);
    return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
}

/**
 * @brief Checks whether the named Tracker desktop entry is a filesystem link.
 * @param name Shortcut name supplied at creation.
 * @return True for a symbolic link, false if absent, or a lookup error.
 */
Result<bool> ReadNativeDesktopShortcut(const Backend&, std::string_view name) {
    const auto desktop = TrackerDesktop();
    if (const auto* error = std::get_if<Error>(&desktop)) {
        return *error;
    }
    const auto status = ShortcutEntryStatus(std::get<Path>(desktop) / name);
    if (const auto* error = std::get_if<Error>(&status)) {
        return *error;
    }
    return std::filesystem::is_symlink(std::get<std::filesystem::file_status>(status));
}

/**
 * @brief Creates the same kind of link as Tracker's Create link command.
 * @param options Validated name and optional target path.
 * @return Created link location or a portable error.
 */
Result<DesktopShortcutResult> CreateNativeDesktopShortcut(
    const Backend&,
    const DesktopShortcutOptions& options) {
    const auto desktop = TrackerDesktop();
    if (const auto* error = std::get_if<Error>(&desktop)) {
        return *error;
    }
    const auto target = options.target_.empty() ? RunningExecutable() : options.target_;
    if (!target.is_absolute()) {
        return Unavailable("The current application path is unavailable");
    }
    const auto status = CheckShortcutTarget(target);
    if (const auto* error = std::get_if<Error>(&status)) {
        return *error;
    }
    auto            destination = std::get<Path>(desktop) / options.name_;
    std::error_code error;
    std::filesystem::create_symlink(target, destination, error);
    if (error) {
        return DesktopShortcutFileError(error);
    }
    return DesktopShortcutResult{DesktopShortcutState::CREATED, std::move(destination)};
}

}  // namespace XOS::Platform::Internal
