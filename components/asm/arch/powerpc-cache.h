/**
 * @file powerpc-cache.h
 * @brief Synchronizes PowerPC instruction fetch when the runtime lacks __clear_cache.
 */

#ifndef XOS_ASM_ARCH_POWERPC_CACHE_H
#define XOS_ASM_ARCH_POWERPC_CACHE_H

#include <cstddef>
#include <cstdint>

#if defined(__powerpc__) || defined(__powerpc64__)
namespace XOS::ASM::Detail {

/**
 * @brief Writes back modified data, invalidates instructions and serializes execution.
 * @param base Page-aligned code address.
 * @param size Number of bytes published.
 */
inline void FlushPowerCode(void* base, std::size_t size) noexcept {
    /*
     * Visit every four-byte instruction so no cache-line size assumption is required.
     */
    auto* start = static_cast<std::uint8_t*>(base);
    for (std::size_t offset = 0; offset < size; offset += 4) {
        __asm__ volatile("dcbst 0,%0" ::"r"(start + offset) : "memory");
    }
    __asm__ volatile("sync" ::: "memory");
    for (std::size_t offset = 0; offset < size; offset += 4) {
        __asm__ volatile("icbi 0,%0" ::"r"(start + offset) : "memory");
    }
    __asm__ volatile("sync\n\tisync" ::: "memory");
}

}

#endif

#endif
