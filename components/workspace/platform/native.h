/**
 * @file native.h
 * @brief Declares the internal host interface selected by the workspace build.
 */

#ifndef XOS_WORKSPACE_PLATFORM_NATIVE_H
#define XOS_WORKSPACE_PLATFORM_NATIVE_H

#include "../file-info.h"
#include "../workspace.h"

#include <filesystem>

namespace XOS::Detail::WorkspaceNative {

/**
 * @brief Reject platform aliases and reserved names.
 * @param part Single nonempty filename.
 * @return True for an ordinary native component.
 */
[[nodiscard]] bool IsValidComponent(const std::filesystem::path& part);

/**
 * @brief Inspect the final entry without following links.
 * @param path Checked absolute host path.
 * @return Entry type including absence, or an error.
 * @throws std::bad_alloc If path allocation fails.
 */
[[nodiscard]] Workspace::Result<std::filesystem::file_type> EntryType(
    const std::filesystem::path& path);

/**
 * @brief Populate optional host attributes.
 * @param path Checked absolute host path.
 * @param info Metadata to augment where supported.
 */
void ReadAttributes(const std::filesystem::path& path, WorkspaceFileInfo& info) noexcept;

/**
 * @brief Rename within a filesystem.
 * @param source Checked original name.
 * @param destination Checked new name.
 * @param replace Permit an occupied destination when true.
 * @return Empty status or a rename error.
 * @throws std::bad_alloc If path allocation fails.
 */
[[nodiscard]] std::error_code
Rename(const std::filesystem::path& source, const std::filesystem::path& destination, bool replace);

}

#endif
