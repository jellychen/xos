/**
 * @file native.h
 * @brief Declares internal platform resource readers.
 */

#ifndef XOS_ME_NATIVE_H
#define XOS_ME_NATIVE_H

#include "me.h"

namespace XOS::Me::Detail {

/**
 * @brief Collects current resident, peak and virtual memory where available.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadMemory(ResourceUsage& usage);

/**
 * @brief Adds platform thread, handle and storage counters.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadCounters(ResourceUsage& usage);

/**
 * @brief Counts descriptors through the native live process directory.
 * @return Number of descriptors excluding the scanner, or nullopt when unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> ReadDescriptorCount() noexcept;

}  // namespace XOS::Me::Detail

#endif  // XOS_ME_NATIVE_H
