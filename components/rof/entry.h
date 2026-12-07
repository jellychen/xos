/**
 * @file entry.h
 * @brief Contains a validated archive index record.
 */

#ifndef NXR_ROF_DETAIL_ENTRY_H
#define NXR_ROF_DETAIL_ENTRY_H

#include "file-info.h"
#include "format.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace XOS::Rof::Detail {

/**
 * @brief Entry metadata and its bounded view into the owning archive mapping.
 */
struct Entry {
    /**
     * @brief Logical byte count, source modification time, and payload encoding.
     */
    std::uint64_t                                                   size_;
    std::optional<std::chrono::sys_time<std::chrono::milliseconds>> modified_;
    StorageKind                                                     kind_;

    /**
     * @brief Make public metadata for an entry.
     * @param path Relative path used to obtain the UTF-8 basename.
     * @return Owning metadata snapshot.
     * @throws std::bad_alloc If the basename cannot be allocated.
     */
    [[nodiscard]] FileInfo GetInfo(std::string_view path) const;

    /**
     * @brief Stored bytes, including the block table for compressed files.
     */
    std::span<const std::uint8_t> payload_;
};

}  // namespace XOS::Rof::Detail

#endif  // NXR_ROF_DETAIL_ENTRY_H
