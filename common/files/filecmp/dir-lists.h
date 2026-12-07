/**
 * @file dir-lists.h
 * @brief Stores immediate directory names and their classification.
 */

#ifndef COMMON_FILES_FILECMP_DIR_LISTS_H
#define COMMON_FILES_FILECMP_DIR_LISTS_H

#include <filesystem>
#include <vector>

namespace XOS::Common::FileCmp {

/**
 * @brief Sorted visible names and classifications from one directory level.
 */
struct DirLists {
    /**
     * @brief Visible names listed on the left and right.
     */
    std::vector<std::filesystem::path> left_list_, right_list_;

    /**
     * @brief Names only on the left and only on the right, and names common to both.
     */
    std::vector<std::filesystem::path> left_only_, right_only_, common_;

    /**
     * @brief Common directories, regular files and entries with incompatible or unavailable types.
     */
    std::vector<std::filesystem::path> common_dirs_, common_files_, common_funny_;
};

}  // namespace XOS::Common::FileCmp

#endif  // COMMON_FILES_FILECMP_DIR_LISTS_H
