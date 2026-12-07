/**
 * @file directory-entry.h
 * @brief Directory entries returned by ROF enumeration and traversal.
 */

#ifndef NXR_ROF_DIRECTORY_ENTRY_H
#define NXR_ROF_DIRECTORY_ENTRY_H

#include "file-info.h"

#include <filesystem>
#include <functional>

namespace XOS::Rof {

/**
 * @brief Path and attributes of a file or directory discovered during enumeration.
 */
struct DirectoryEntry {
    /**
     * @brief Archive-relative path or absolute virtual path, depending on the source.
     */
    std::filesystem::path path_;

    /**
     * @brief Attributes captured when the entry was enumerated.
     */
    FileInfo info_;
};

/**
 * @brief Visitor for a borrowed traversal entry. Return true to continue or false to stop.
 * @details The reference is valid only during the call. A requested stop is successful.
 */
using EntryVisitor = std::function<bool(const DirectoryEntry&)>;

}  // namespace XOS::Rof

#endif  // NXR_ROF_DIRECTORY_ENTRY_H
