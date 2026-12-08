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
     * @brief Visible names from the left directory in sorted order.
     */
    std::vector<std::filesystem::path> left_list_;

    /**
     * @brief Visible names from the right directory in sorted order.
     */
    std::vector<std::filesystem::path> right_list_;

    /**
     * @brief Visible names found only in the left directory.
     */
    std::vector<std::filesystem::path> left_only_;

    /**
     * @brief Visible names found only in the right directory.
     */
    std::vector<std::filesystem::path> right_only_;

    /**
     * @brief Names with entries on both sides, kept in their left-directory spelling.
     */
    std::vector<std::filesystem::path> common_;

    /**
     * @brief Common names whose entries are both directories.
     */
    std::vector<std::filesystem::path> common_dirs_;

    /**
     * @brief Common names whose entries are both regular files.
     */
    std::vector<std::filesystem::path> common_files_;

    /**
     * @brief Common names with unsupported, unavailable, or mismatched entry types.
     */
    std::vector<std::filesystem::path> common_funny_;
};

}  // namespace XOS::Common::FileCmp

#endif  // COMMON_FILES_FILECMP_DIR_LISTS_H
