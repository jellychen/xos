/**
 * @file digest.h
 * @brief Computes the 20-byte identifiers used by the v1 wire protocol.
 */

#ifndef XOS_TORRENT_DIGEST_H
#define XOS_TORRENT_DIGEST_H

#include <array>
#include <string_view>

namespace XOS::Torrent::Detail {

/**
 * @brief Binary SHA-1 digest or 20-byte peer identifier.
 */
using Digest = std::array<char, 20>;

/**
 * @brief Hashes the exact encoded bytes or payload bytes supplied by the caller.
 * @param bytes Borrowed input.
 * @return Binary SHA-1 digest.
 */
[[nodiscard]] Digest Sha1(std::string_view bytes) noexcept;

}

#endif
