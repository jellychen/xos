/**
 * @file search-options.h
 * @brief Controls traversal, filtering and pagination for one search.
 */

#ifndef XOS_WORKSPACE_SEARCH_OPTIONS_H
#define XOS_WORKSPACE_SEARCH_OPTIONS_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace XOS {

/**
 * @brief Select a primary sort key for search results.
 */
enum class WorkspaceSort {
    /**
     * @brief Full workspace-relative path.
     */
    PATH,

    /**
     * @brief Final component.
     */
    NAME,

    /**
     * @brief Logical byte length.
     */
    SIZE,

    /**
     * @brief Last modification time.
     */
    MODIFIED,
};

/**
 * @brief Controls traversal, filtering and pagination for one search.
 */
struct WorkspaceSearchOptions {
    /**
     * @brief Descend into matching and nonmatching directories when true.
     */
    bool recursive_ = false;

    /**
     * @brief Filename glob with star and question mark. Empty matches every name.
     */
    std::filesystem::path pattern_;

    /**
     * @brief Accepted final extensions including the dot. Empty disables the filter.
     */
    std::vector<std::filesystem::path> extensions_;

    /**
     * @brief Return regular files.
     */
    bool include_files_ = true;

    /**
     * @brief Return directories when no file-only filter is active.
     */
    bool include_directories_ = true;

    /**
     * @brief Include hidden entries and descend into hidden directories.
     */
    bool include_hidden_ = true;

    /**
     * @brief Use exact character comparisons instead of ASCII case folding.
     */
    bool case_sensitive_ = true;

    /**
     * @brief Inclusive minimum regular file size in bytes.
     */
    std::optional<std::uintmax_t> min_size_;

    /**
     * @brief Inclusive maximum regular file size in bytes.
     */
    std::optional<std::uintmax_t> max_size_;

    /**
     * @brief Maximum depth relative to the search root. One selects direct children.
     */
    std::size_t max_depth_ = std::size_t(-1);

    /**
     * @brief Primary ordering key, with ascending paths for ties.
     */
    WorkspaceSort sort_by_ = WorkspaceSort::PATH;

    /**
     * @brief Reverse only the primary ordering key.
     */
    bool descending_ = false;

    /**
     * @brief Number of sorted results to skip.
     */
    std::size_t offset_ = 0;

    /**
     * @brief Maximum number of returned results.
     */
    std::size_t limit_ = std::size_t(-1);
};

}

#endif
