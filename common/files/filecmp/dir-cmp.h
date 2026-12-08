/**
 * @file dir-cmp.h
 * @brief Compares directories with filecmp-style groups and reports.
 */

#ifndef COMMON_FILES_FILECMP_DIR_CMP_H
#define COMMON_FILES_FILECMP_DIR_CMP_H

#include "dir-lists.h"
#include "dir-options.h"
#include "compare.h"

#include <iostream>
#include <map>
#include <memory>

namespace XOS::Common::FileCmp {

/**
 * @brief Captures immediate visible entries and compares file contents or subdirectories on demand.
 */
class DirCmp final {
public:

    /**
     * @brief List and classify one level of two directories.
     * @param left Left directory.
     * @param right Right directory.
     * @param options Borrowed comparison settings, copied once for child comparisons.
     * @return Comparison object or a directory enumeration error.
     */
    [[nodiscard]] static Path::PathResult<DirCmp>
    Create(Path::PathView left, Path::PathView right, const DirOptions& options = {});

    /**
     * @brief Borrow the left directory path.
     * @return Path stored in this comparison.
     */
    [[nodiscard]] const std::filesystem::path& Left() const noexcept;

    /**
     * @brief Borrow the right directory path.
     * @return Path stored in this comparison.
     */
    [[nodiscard]] const std::filesystem::path& Right() const noexcept;

    /**
     * @brief Borrow the classified directory names.
     * @return Stable view of immediate names and groups.
     */
    [[nodiscard]] const DirLists& Lists() const noexcept;

    /**
     * @brief Compare files common to the current directory level.
     * @return File matches, differences and errors.
     */
    [[nodiscard]] FileGroups CompareFiles() const;

    /**
     * @brief Construct one comparison for a named common subdirectory.
     * @param name Name from common_dirs_.
     * @return Child comparison or a lookup or enumeration error.
     */
    [[nodiscard]] Path::PathResult<DirCmp> Subdir(Path::PathView name) const;

    /**
     * @brief Construct comparisons for the common immediate subdirectories.
     * @return Directory names mapped to child comparisons, or an enumeration error.
     */
    [[nodiscard]] Path::PathResult<std::map<std::filesystem::path, DirCmp>> Subdirectories() const;

    /**
     * @brief Write a report for the current directory level.
     * @param output Destination stream.
     * @return Empty status or an I/O error.
     * @throws std::bad_alloc If report storage or the output stream cannot allocate.
     */
    [[nodiscard]] std::error_code Report(std::ostream& output = std::cout) const;

    /**
     * @brief Write reports for this directory and its immediate common children.
     * @param output Destination stream.
     * @return Empty status or an enumeration or output error.
     * @throws std::bad_alloc If report storage or the output stream cannot allocate.
     */
    [[nodiscard]] std::error_code ReportPartialClosure(std::ostream& output = std::cout) const;

    /**
     * @brief Recursively report this directory and all common subdirectory pairs.
     * @param output Destination stream.
     * @return Empty status or a traversal, cycle, or output error.
     * @throws std::bad_alloc If report storage or the output stream cannot allocate.
     */
    [[nodiscard]] std::error_code ReportFullClosure(std::ostream& output = std::cout) const;

private:

    /**
     * @brief Own directory paths and share options across descendants.
     * @param left Owned left path.
     * @param right Owned right path.
     * @param options Shared immutable configuration.
     */
    DirCmp(
        std::filesystem::path             left,
        std::filesystem::path             right,
        std::shared_ptr<const DirOptions> options);

    /**
     * @brief Enumerate and classify without reading file contents.
     * @return Empty code or an enumeration error.
     */
    [[nodiscard]] std::error_code Classify();

    /**
     * @brief Borrow the right-side spelling for one common entry.
     * @param name Corresponding name on the left.
     * @return Exact spelling in the right directory.
     */
    [[nodiscard]] const std::filesystem::path& RightName(const std::filesystem::path& name) const;

    /**
     * @brief Path to the left directory in this comparison.
     */
    std::filesystem::path left_;

    /**
     * @brief Path to the right directory in this comparison.
     */
    std::filesystem::path right_;

    /**
     * @brief Immutable comparison options shared by the root comparison and its descendants.
     */
    std::shared_ptr<const DirOptions> options_;

    /**
     * @brief Sorted names and classifications captured from the immediate directories.
     */
    DirLists lists_;

    /**
     * @brief Exact right-directory spelling of each name matched to the left directory.
     */
    std::map<std::filesystem::path, std::filesystem::path> right_names_;
};

}  // namespace XOS::Common::FileCmp

#endif  // COMMON_FILES_FILECMP_DIR_CMP_H
