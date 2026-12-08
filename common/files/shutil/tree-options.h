/**
 * @file tree-options.h
 * @brief Configures recursive copies without transferring ownership of callbacks or paths.
 */

#ifndef COMMON_FILES_SHUTIL_TREE_OPTIONS_H
#define COMMON_FILES_SHUTIL_TREE_OPTIONS_H

#include "../../path/path.h"

#include <functional>

namespace XOS::Common::Shutil {

/**
 * @brief Directory-specific filter returning the entry names to skip.
 */
using IgnoreCallback = std::function<std::vector<std::filesystem::path>(
    const std::filesystem::path&,
    std::span<const std::filesystem::path>)>;

/**
 * @brief Optional file-copy override receiving borrowed source and destination.
 */
using CopyCallback =
    std::function<Path::PathResult<std::filesystem::path>(Path::PathView, Path::PathView)>;

/**
 * @brief Options corresponding to Python's copytree keyword arguments.
 */
struct TreeOptions {
    /**
     * @brief Preserve symbolic links as links when true. Otherwise copy their targets.
     */
    bool symlinks_ = false;

    /**
     * @brief Skip dangling links when copying their targets.
     */
    bool ignore_dangling_symlinks_ = false;

    /**
     * @brief Merge into existing directories and overwrite existing regular files when true.
     */
    bool dirs_exist_ok_ = false;

    /**
     * @brief Optional filter for directory entries and override for copying regular files.
     */
    IgnoreCallback ignore_;

    /**
     * @brief Optional replacement for the default copy operation on regular files.
     */
    CopyCallback copy_function_;
};

}  // namespace XOS::Common::Shutil

#endif  // COMMON_FILES_SHUTIL_TREE_OPTIONS_H
