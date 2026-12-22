/**
 * @file arena.cc
 * @brief Recycles small arena pages without locking or changing the default allocator.
 */

#include "arena.h"

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Maximum page request in bytes eligible for per-thread caching.
 */
constexpr size_t kPooledBytes = 32768;

/**
 * @brief Reuses medium pages across calls on one worker. Large pages bypass the pool.
 * @return Thread-owned resource whose cached pages are released at thread exit.
 */
std::pmr::memory_resource* PagePool() {
    /*
     * Limit chunk growth for short jobs. A large model must not pin its largest
     * contiguous allocations in each worker's cache.
     */
    thread_local std::pmr::unsynchronized_pool_resource pool(
        std::pmr::pool_options{4, kPooledBytes}, std::pmr::new_delete_resource());
    return &pool;
}

}

/**
 * @brief Avoids geometric first-page growth for large, predictable runs of allocations.
 * @param bytes Expected working set size in bytes, excluding alignment overhead.
 */
Arena::Arena(size_t bytes)
    : block_(bytes > kPooledBytes ? std::make_unique_for_overwrite<std::byte[]>(bytes) : nullptr),
      memory_(
          block_ ? block_.get() : storage_.data(),
          block_ ? bytes : storage_.size(),
          PagePool()) {
}

/**
 * @brief Exposes the local page cursor without transferring ownership.
 * @return Borrowed resource for containers with shorter lifetimes than this arena.
 */
std::pmr::memory_resource* Arena::Resource() noexcept {
    return &memory_;
}

}
