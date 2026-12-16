/**
 * @file byte-scan.h
 * @brief Bounded byte operations on unaligned file pages and shifted deduplication candidates.
 */

#ifndef STRATA_FS_BYTE_SCAN_H
#define STRATA_FS_BYTE_SCAN_H

#include "database/record.h"

namespace XOS::Strata::Detail {

/**
 * @brief Find the longest identical prefix of two equally bounded ranges.
 * @param first Start of the new candidate.
 * @param second Start of the verified source.
 * @param size Accessible bytes in both ranges.
 * @return Number of identical leading bytes.
 */
[[nodiscard]] std::size_t
CommonPrefix(const unsigned char* first, const unsigned char* second, std::size_t size) noexcept;

/**
 * @brief Find the longest identical suffix before an anchor.
 * @param first One past the new candidate range.
 * @param second One past the source range.
 * @param size Accessible bytes before each pointer.
 * @return Number of identical trailing bytes.
 */
[[nodiscard]] std::size_t
CommonSuffix(const unsigned char* first, const unsigned char* second, std::size_t size) noexcept;

/**
 * @brief Omit a zero-filled tail without changing the logical file length.
 * @param bytes Original plaintext.
 * @return Length of the prefix ending with the last nonzero byte, or zero.
 */
[[nodiscard]] std::size_t StoredPrefix(ByteView bytes) noexcept;

/**
 * @brief Hash bounded content anchors selected by the binary page signature.
 * @param bytes Page no larger than 64 KiB.
 * @param anchors Output signatures with a 16-bit byte offset in the low bits.
 * @return Number of signatures written, in strictly increasing offset order.
 */
[[nodiscard]] unsigned ContentAnchors(ByteView bytes, std::span<std::uint64_t> anchors) noexcept;

#ifndef STRATA_NO_COMPRESSION
/**
 * @brief Use the page histogram to decide whether to try lossless compression.
 * @param bytes Page or partial page.
 * @return True when the original sampling policy favors compression.
 */
[[nodiscard]] bool TryCompression(ByteView bytes) noexcept;
#endif

}

#endif
