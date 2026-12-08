/**
 * @file compare.h
 * @brief Compares regular files and groups comparisons with Python filecmp semantics.
 */

#ifndef COMMON_FILES_FILECMP_COMPARE_H
#define COMMON_FILES_FILECMP_COMPARE_H

#include "../../path/path.h"

namespace XOS::Common::FileCmp {

/**
 * @brief Names grouped by the outcome of a batch comparison.
 */
struct FileGroups {
    /**
     * @brief Names whose left and right files compare equal.
     */
    std::vector<std::filesystem::path> match_;

    /**
     * @brief Names whose left and right files compare unequal.
     */
    std::vector<std::filesystem::path> mismatch_;

    /**
     * @brief Names that could not be compared because an operation failed.
     */
    std::vector<std::filesystem::path> errors_;
};

/**
 * @brief Compare regular files by metadata or content.
 * @param first Borrowed path to check.
 * @param second Borrowed path to compare against.
 * @param shallow Allow equality by metadata and reuse cached results of byte comparisons.
 * @return Comparison or a system error. Non-regular entries compare unequal.
 * @details Set shallow to false to read the current bytes of equal-sized files on each call.
 *          Coordinate with writers when a consistent snapshot is required.
 */
[[nodiscard]] Path::PathResult<bool>
Cmp(Path::PathView first, Path::PathView second, bool shallow = true);

/**
 * @brief Compare common names in two directories.
 * @param left Left directory.
 * @param right Right directory.
 * @param names Borrowed names in result order.
 * @param shallow Allow metadata and cached comparisons to imply equality.
 * @return Groups of copied names or an invalid directory argument.
 */
[[nodiscard]] Path::PathResult<FileGroups> CmpFiles(
    Path::PathView                  left,
    Path::PathView                  right,
    std::span<const Path::PathView> names,
    bool                            shallow = true);

/**
 * @brief Compare common names supplied as a braced list.
 * @param left Left directory.
 * @param right Right directory.
 * @param names Borrowed names in result order.
 * @param shallow Allow metadata and cached comparisons to imply equality.
 * @return Grouped outcomes or an invalid directory argument.
 */
[[nodiscard]] inline Path::PathResult<FileGroups> CmpFiles(
    Path::PathView                        left,
    Path::PathView                        right,
    std::initializer_list<Path::PathView> names,
    bool                                  shallow = true) {
    return CmpFiles(
        left, right, std::span<const Path::PathView>(names.begin(), names.size()), shallow);
}

/**
 * @brief Remove cached comparison results used by shallow comparisons.
 */
void ClearCache();

}  // namespace XOS::Common::FileCmp

#endif  // COMMON_FILES_FILECMP_COMPARE_H
