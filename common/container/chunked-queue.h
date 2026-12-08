/**
 * @file chunked-queue.h
 * @brief Exposes Abseil chunk-based queue storage.
 */

#ifndef COMMON_CONTAINER_CHUNKED_QUEUE_H
#define COMMON_CONTAINER_CHUNKED_QUEUE_H

#include <absl/container/chunked_queue.h>

#include <cstddef>
#include <memory>

namespace XOS::Common {

/**
 * @brief Stores a queue in bounded-size chunks to avoid relocating existing values.
 * @tparam T Element type.
 * @tparam MinBlockSize Minimum number of elements per block, or zero for Abseil's default.
 * @tparam MaxBlockSize Maximum number of elements per block, or zero for Abseil's default.
 * @tparam Allocator Allocator used to manage blocks.
 */
template <
    typename T,
    std::size_t MinBlockSize = 0,
    std::size_t MaxBlockSize = MinBlockSize,
    typename Allocator       = std::allocator<T>>
using ChunkedQueue = absl::chunked_queue<T, MinBlockSize, MaxBlockSize, Allocator>;

}  // namespace XOS::Common

#endif  // COMMON_CONTAINER_CHUNKED_QUEUE_H
