/**
 * @file block-request.h
 * @brief Defines bounded BitTorrent block requests shared by the scheduler and wire encoder.
 */

#ifndef XOS_TORRENT_BLOCK_REQUEST_H
#define XOS_TORRENT_BLOCK_REQUEST_H

#include <cstddef>
#include <cstdint>

namespace XOS::Torrent::Detail {

/**
 * @brief Largest payload of a single request.
 */
inline constexpr std::uint32_t kBlockLength = 16 * 1024;

/**
 * @brief Request window for peers that omit the optional BEP 10 limit.
 */
inline constexpr std::size_t kDefaultBlockRequests = 32;

/**
 * @brief Highest number of simultaneous requests supported by a single peer connection.
 */
inline constexpr std::size_t kMaxBlockRequests = 256;

/**
 * @brief Maximum number of blocks reserved across the active request window and its refill.
 */
inline constexpr std::size_t kMaxQueuedBlocks = 2 * kMaxBlockRequests;

/**
 * @brief Wire coordinates of one requested payload block.
 */
struct BlockRequest {
    /**
     * @brief Zero-based piece index.
     */
    std::uint32_t piece_;
    /**
     * @brief Offset in bytes within the piece.
     */
    std::uint32_t offset_;
    /**
     * @brief Requested byte count. The final block of a piece can be short.
     */
    std::uint32_t length_;
};

}

#endif
