/**
 * @file dir-options.h
 * @brief Defines default name filters and traversal settings for directory comparison.
 */

#ifndef COMMON_FILES_FILECMP_DIR_OPTIONS_H
#define COMMON_FILES_FILECMP_DIR_OPTIONS_H

#include <array>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace XOS::Common::FileCmp {

/**
 * @brief Python filecmp default names excluded from directory comparisons.
 */
inline constexpr std::array<std::string_view, 8>
    kDefaultIgnores{"RCS", "CVS", "tags", ".git", ".hg", ".bzr", "_darcs", "__pycache__"};

/**
 * @brief Directory comparison settings shared by children.
 */
struct DirOptions {
    /**
     * @brief Metadata equality is sufficient when true.
     */
    bool shallow_ = true;

    /**
     * @brief Excluded names, or nullopt to use the default ignore list.
     */
    std::optional<std::vector<std::filesystem::path>> ignore_;

    /**
     * @brief Additional hidden names.
     */
    std::vector<std::filesystem::path> hide_{".", ".."};
};

}  // namespace XOS::Common::FileCmp

#endif  // COMMON_FILES_FILECMP_DIR_OPTIONS_H
