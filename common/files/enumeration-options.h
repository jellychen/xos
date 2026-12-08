/**
 * @file enumeration-options.h
 * @brief Controls matching, depth and error handling for directory enumeration.
 */

#ifndef COMMON_FILES_ENUMERATION_OPTIONS_H
#define COMMON_FILES_ENUMERATION_OPTIONS_H

#include "entry.h"

#include <cstddef>

namespace XOS::Common {

/**
 * @brief Options copied when opening a directory cursor.
 */
struct FileEnumerationOptions {
    /**
     * @brief Determines how a pattern applies to directories and descendants.
     */
    enum class FolderSearch {
        /**
         * @brief Match at the root, then return all selected kinds below matched folders.
         */
        MATCH_ONLY,
        /**
         * @brief Search every traversable folder and match each item's name.
         */
        ALL,
    };

    /**
     * @brief Determines whether a directory read or metadata error ends the search.
     */
    enum class ErrorPolicy {
        /**
         * @brief Return the first error and release the traversal handles.
         */
        STOP,
        /**
         * @brief Continue with the next available entry or directory after recoverable errors.
         */
        SKIP,
    };

    /**
     * @brief Native filename glob. Empty matches every name. Patterns apply to a single name.
     */
    std::filesystem::path::string_type pattern_;

    /**
     * @brief Entry kinds to return. This filter does not affect which directories are traversed.
     */
    FileEntryType types_ = FileEntryType::ALL;

    /**
     * @brief When true, traverse ordinary child directories.
     */
    bool recursive_ = false;

    /**
     * @brief When true, skip metadata. Requires a non-recursive search with all types selected.
     */
    bool names_only_ = false;

    /**
     * @brief Return the native `..` entry when present. Requires a non-recursive search.
     */
    bool include_parent_ = false;

    /**
     * @brief Maximum descent depth. Zero only lists entries in the root.
     */
    std::size_t max_depth_ = 64;

    /**
     * @brief Apply the filename glob to recursive traversal.
     */
    FolderSearch folder_search_ = FolderSearch::MATCH_ONLY;

    /**
     * @brief Handle errors after a successful open. Root errors are always reported by Open().
     */
    ErrorPolicy error_policy_ = ErrorPolicy::STOP;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_ENUMERATION_OPTIONS_H
