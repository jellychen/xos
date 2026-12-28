/**
 * @file stream.h
 * @brief Declares helpers for workspace streaming operations.
 */

#ifndef XOS_WORKSPACE_STREAM_H
#define XOS_WORKSPACE_STREAM_H

#include "workspace.h"

namespace XOS::Detail {

/**
 * @brief Split a byte stream at LF boundaries, accepting CRLF across chunks.
 * @param space Workspace owning the path boundary.
 * @param path Relative regular file name.
 * @param count Maximum number of lines.
 * @param tail Retain a suffix instead of a prefix.
 * @return Owned lines with terminators removed or a transfer error.
 * @throws std::bad_alloc If line storage cannot be allocated.
 */
[[nodiscard]] Workspace::Result<std::vector<std::string>> ReadSelectedLines(
    const Workspace&       space,
    const Workspace::Path& path,
    std::size_t            count,
    bool                   tail);

/**
 * @brief Extend a CRC32C across a file chunk.
 * @param previous CRC32C of preceding bytes, initially zero.
 * @param bytes Borrowed next chunk.
 * @return Running CRC32C value.
 */
[[nodiscard]] std::uint32_t ExtendChecksum(
    std::uint32_t                 previous,
    std::span<const std::uint8_t> bytes) noexcept;

}

#endif
