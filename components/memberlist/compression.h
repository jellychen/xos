/**
 * @file compression.h
 * @brief Memberlist's least-significant-bit-first LZW coding.
 */

#ifndef XOS_MEMBERLIST_COMPRESSION_H
#define XOS_MEMBERLIST_COMPRESSION_H

#include "backend-types.h"

#include <optional>
#include <span>

namespace XOS::Memberlist::Detail {

/**
 * @brief Encodes a message with the memberlist LZW dialect.
 * @param data Uncompressed bytes.
 * @param limit Maximum stored output bytes.
 * @return Compressed stream with an end marker, or empty bytes if it would exceed limit.
 */
Bytes Compress(std::span<const std::uint8_t> data, std::size_t limit);

/**
 * @brief Expands a memberlist LZW stream with an output limit.
 * @param data Compressed source bytes.
 * @param limit Maximum uncompressed bytes.
 * @return Decoded bytes, or nullopt for malformed or oversized input.
 */
std::optional<Bytes> Decompress(std::span<const std::uint8_t> data, std::size_t limit);

}

#endif
