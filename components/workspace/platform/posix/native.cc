/**
 * @file native.cc
 * @brief Implements POSIX workspace file operations.
 */

#include "../native.h"

namespace XOS::Detail::WorkspaceNative {

/**
 * @brief Reject platform aliases and reserved names.
 * @param part Single nonempty filename.
 * @return True for an ordinary native component.
 */
bool IsValidComponent(const std::filesystem::path& part) {
    /*
     * Separators and NUL units have already been rejected by the path walker.
     */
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

}
