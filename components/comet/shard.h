/**
 * @file shard.h
 * @brief Selects a stable session shard on any platform.
 */

#ifndef XOS_COMET_SHARD_H
#define XOS_COMET_SHARD_H

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace XOS::Comet {

/**
 * @brief Compute the listener index for a session ID.
 * @param session Exact identifier bytes.
 * @param shards Positive number of listener ports.
 * @return Zero-based shard index, or zero for a single listener.
 */
[[nodiscard]] inline std::size_t GetSessionShard(
    std::string_view session,
    std::size_t      shards) noexcept {
    if (shards <= 1) {
        return 0;
    }
    // Use a fixed byte hash so clients and servers built with different libraries agree.
    std::uint64_t value = 14695981039346656037ull;
    for (const unsigned char byte : session) {
        value = (value ^ byte) * 1099511628211ull;
    }
    return static_cast<std::size_t>(value % shards);
}

}  // namespace XOS::Comet

#endif
