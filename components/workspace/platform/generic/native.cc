/**
 * @file native.cc
 * @brief Implements GENERIC workspace file operations.
 */

#include "../native.h"

namespace XOS::Detail::WorkspaceNative {

/**
 * @brief Reject platform aliases and reserved names.
 * @param part Single nonempty filename.
 * @return True for an ordinary native component.
 */
bool IsValidComponent(const std::filesystem::path& part) {
    return !part.empty();
}

/**
 * @brief Inspect the final entry without following links.
 * @param path Checked absolute host path.
 * @return Entry type including absence, or an error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<std::filesystem::file_type> EntryType(const std::filesystem::path& path) {
    /*
     * Distinguish absence from denied lookups and dangling links.
     */
    std::error_code error;
    const auto      status = std::filesystem::symlink_status(path, error);
    if (error && error != std::errc::no_such_file_or_directory) {
        return Workspace::Result<std::filesystem::file_type>::Failure(error);
    }
    return Workspace::Result<std::filesystem::file_type>::Success(
        error ? std::filesystem::file_type::not_found : status.type());
}

/**
 * @brief Populate optional host attributes.
 * @param path Checked absolute host path.
 * @param info Metadata to augment where supported.
 */
void ReadAttributes(const std::filesystem::path& path, WorkspaceFileInfo& info) noexcept {
    static_cast<void>(path);
    static_cast<void>(info);
}

/**
 * @brief Rename within a filesystem.
 * @param source Checked original name.
 * @param destination Checked new name.
 * @param replace Permit an occupied destination when true.
 * @return Empty status or a rename error.
 * @throws std::bad_alloc If path allocation fails.
 */
std::error_code Rename(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    bool                         replace) {
    /*
     * Hosts lacking an exclusive rename require caller coordination across this check.
     */
    std::error_code error;
    if (!replace) {
        const auto type = EntryType(destination);
        if (!type) {
            return type.GetError();
        }
        if (type.GetValue() != std::filesystem::file_type::not_found) {
            return std::make_error_code(std::errc::file_exists);
        }
    }
    std::filesystem::rename(source, destination, error);
    return error;
}

}
