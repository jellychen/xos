/**
 * @file name-change.h
 * @brief Validated, ordered namespace operations for the current private transaction.
 */

#ifndef STRATA_FS_NAME_CHANGE_H
#define STRATA_FS_NAME_CHANGE_H

#include <bitset>
#include <functional>
#include <string>

namespace XOS::Strata::Detail {

/**
 * @brief A regular file creation, empty unlink, or empty move to an unoccupied name.
 */
struct NameChange {
    /**
     * @brief Canonical names. An empty source denotes creation, an empty target deletion.
     */
    std::string source_, target_;

    /**
     * @brief Creation permissions including the regular file bit. Zero for other operations.
     */
    int mode_ = 0;
};

/**
 * @brief Conservative dependency filter. A collision only causes earlier materialization.
 */
class ChangedNames {
public:

    /**
     * @brief Mark the canonical source or target before accepting another operation.
     * @param path Nonempty regular file name.
     */
    void Add(const std::string& path) noexcept {
        const auto hash             = std::hash<std::string>{}(path);
        bits_[hash & 32767]         = true;
        bits_[(hash >> 16) & 32767] = true;
    }

    /**
     * @brief Check whether a preceding command may have changed the requested path.
     * @param path Canonical file or directory name.
     * @return False only for independent names.
     */
    [[nodiscard]] bool Contains(const std::string& path) const noexcept {
        const auto hash = std::hash<std::string>{}(path);
        return bits_[hash & 32767] && bits_[(hash >> 16) & 32767];
    }

    /**
     * @brief Clear the whole filter after applying the preceding commands.
     */
    void Clear() noexcept {
        bits_.reset();
    }

private:

    /**
     * @brief Two slots per touched path in a fixed four KiB allocation.
     */
    std::bitset<32768> bits_;
};

}

#endif
