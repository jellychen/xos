/**
 * @file options.h
 * @brief Defines portable dialog settings and selection cardinality.
 */

#ifndef XOS_FILE_SELECTOR_OPTIONS_H
#define XOS_FILE_SELECTOR_OPTIONS_H

#include <filesystem>
#include <string>
#include <vector>

namespace XOS::FileSelector {

/**
 * @brief Choose one kind of existing filesystem item per request.
 */
enum class Mode {
    /**
     * @brief Accept exactly one file.
     */
    FILE,

    /**
     * @brief Accept one or more files.
     */
    FILES,

    /**
     * @brief Accept exactly one directory.
     */
    FOLDER,
};

/**
 * @brief Aggregate settings for a picker. Default construction uses system defaults.
 */
struct Options {
    /**
     * @brief Alternative ASCII suffixes such as "png", ".JPG" or "*.tar.gz".
     * @details Matching ignores ASCII case. An empty list accepts all files.
     *          Leave empty for folder selection.
     */
    std::vector<std::string> extensions_{};

    /**
     * @brief Optional NUL-free UTF-8 prompt, subject to the system dialog's UI policy.
     */
    std::string title_{};

    /**
     * @brief Optional absolute starting directory. The system may restore its last location.
     */
    std::filesystem::path initial_directory_{};
};

}

#endif
