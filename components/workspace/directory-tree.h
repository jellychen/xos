/**
 * @file directory-tree.h
 * @brief Owns one directory tree node with children in path order.
 */

#ifndef XOS_WORKSPACE_DIRECTORY_TREE_H
#define XOS_WORKSPACE_DIRECTORY_TREE_H

#include <filesystem>
#include <vector>

namespace XOS {

/**
 * @brief Owns one directory tree node with children in path order.
 */
struct WorkspaceDirectoryTree {
    /**
     * @brief Name relative to the workspace root.
     */
    std::filesystem::path path_;

    /**
     * @brief Entry kind without following links.
     */
    std::filesystem::file_type type_ = std::filesystem::file_type::none;

    /**
     * @brief Nested entries, empty for leaves and empty directories.
     */
    std::vector<WorkspaceDirectoryTree> children_;
};

}

#endif
