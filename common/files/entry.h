/**
 * @file entry.h
 * @brief Describes a single entry returned by a directory enumeration.
 */

#ifndef COMMON_FILES_ENTRY_H
#define COMMON_FILES_ENTRY_H

#include "../time/clock.h"

#include <cstdint>
#include <filesystem>
#include <optional>

namespace XOS::Common {

/**
 * @brief Entry kinds, also usable as a bit mask when selecting results.
 */
enum class FileEntryType : std::uint8_t {
    /**
     * @brief Only a name was requested.
     */
    UNKNOWN = 0,
    /**
     * @brief Regular file.
     */
    FILE = 1,
    /**
     * @brief Ordinary directory.
     */
    DIRECTORY = 2,
    /**
     * @brief Symbolic link or Windows reparse point.
     */
    LINK = 4,
    /**
     * @brief Another entry kind, such as a FIFO or socket.
     */
    OTHER = 8,
    /**
     * @brief All known entry kinds.
     */
    ALL = 15,
};

/**
 * @brief Select more than one entry kind.
 * @param left First mask of entry kinds.
 * @param right Second mask of entry kinds.
 * @return Combined mask.
 */
[[nodiscard]] constexpr FileEntryType operator|(FileEntryType left, FileEntryType right) noexcept {
    return static_cast<FileEntryType>(static_cast<unsigned>(left) | static_cast<unsigned>(right));
}

/**
 * @brief A display path and an optional snapshot of entry metadata.
 */
struct FileEntry {
    /**
     * @brief Entry path beginning with the root spelling supplied to the enumerator.
     */
    std::filesystem::path path_;

    /**
     * @brief Native kind, or UNKNOWN in names-only mode.
     */
    FileEntryType type_ = FileEntryType::UNKNOWN;

    /**
     * @brief Logical size for a regular file, in bytes. Zero for other entries.
     */
    std::uintmax_t size_ = 0;

    /**
     * @brief Last modified time at millisecond resolution. Empty if unavailable or unrequested.
     */
    std::optional<SystemTime> modified_;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_ENTRY_H
