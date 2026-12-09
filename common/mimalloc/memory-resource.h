/**
 * @file memory-resource.h
 * @brief Adapts mimalloc to standard polymorphic allocators.
 */

#ifndef COMMON_MIMALLOC_MEMORY_RESOURCE_H
#define COMMON_MIMALLOC_MEMORY_RESOURCE_H

#if __has_include(<memory_resource>)
#include <memory_resource>
#endif

#if defined(__cpp_lib_memory_resource)
#define COMMON_MIMALLOC_HAS_PMR 1
#else
#define COMMON_MIMALLOC_HAS_PMR 0
#endif

#if COMMON_MIMALLOC_HAS_PMR

namespace XOS::Common::Mimalloc {

/**
 * @brief Provides a shared memory resource for standard PMR containers.
 * @return A borrowed, thread-safe resource that stays valid through process shutdown.
 * @details Builds with C++ exceptions disabled terminate if a resource allocation fails.
 */
[[nodiscard]] std::pmr::memory_resource* MemoryResource() noexcept;

}  // namespace XOS::Common::Mimalloc

#endif  // COMMON_MIMALLOC_HAS_PMR

#endif  // COMMON_MIMALLOC_MEMORY_RESOURCE_H
