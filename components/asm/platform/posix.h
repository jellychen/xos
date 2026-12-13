/**
 * @file posix.h
 * @brief Shares anonymous mappings across POSIX systems.
 */

#ifndef XOS_ASM_PLATFORM_POSIX_H
#define XOS_ASM_PLATFORM_POSIX_H

#include "../asm.h"

#if defined(__powerpc__) || defined(__powerpc64__)
#include "../arch/powerpc-cache.h"
#endif

#include <cerrno>
#include <cstring>

#include <sys/mman.h>
#if defined(__APPLE__)
#include <libkern/OSCacheControl.h>
#endif

#if (defined(MAP_ANONYMOUS) || defined(MAP_ANON)) && (defined(__GNUC__) || defined(__clang__))
namespace XOS::ASM::Detail {

/**
 * @brief Copies trusted bytes and synchronizes the executable mapping.
 * @param base Receives the allocation to release even if sealing fails.
 * @param bytes Native function borrowed during publication.
 * @return READY only when the entire allocation is executable.
 */
[[nodiscard]] inline Status MapCode(void*& base, std::span<const std::uint8_t> bytes) noexcept {
    /*
     * Use the same byte count for allocation, protection and cache synchronization.
     */
    const auto size = bytes.size();

    /*
     * BSD systems may expose only the shorter spelling.
     */
#if defined(MAP_ANONYMOUS)
    constexpr int kAnonymous = MAP_ANONYMOUS;
#else
    constexpr int kAnonymous = MAP_ANON;
#endif
    base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | kAnonymous, -1, 0);
    if (base == MAP_FAILED) {
        base = nullptr;
        return errno == ENOMEM ? Status::OUT_OF_MEMORY : Status::UNSUPPORTED;
    }

    /*
     * Address zero cannot be represented as a callable C++ function.
     */
    if (!base) {
        munmap(base, size);
        return Status::UNSUPPORTED;
    }
    std::memcpy(base, bytes.data(), size);
    if (mprotect(base, size, PROT_READ | PROT_EXEC) != 0) {
        return Status::UNSUPPORTED;
    }

#if defined(__APPLE__)
    sys_icache_invalidate(base, size);
#elif defined(__powerpc__) || defined(__powerpc64__)
    FlushPowerCode(base, size);
#elif defined(__s390x__)
    /*
     * The instruction and data caches are coherent. Serialize the publishing CPU.
     */
    __asm__ volatile("bcr 15,0" ::: "memory");
#else
    /*
     * The compiler supplies the target-specific instruction synchronization.
     */
    auto* begin = static_cast<char*>(base);
    __builtin___clear_cache(begin, begin + size);
#endif
    return Status::READY;
}

/**
 * @brief Releases a private mapping after its final use.
 * @param base Non-null mapping base.
 * @param size Original mapping size in bytes.
 */
inline void ReleaseCode(void* base, [[maybe_unused]] std::size_t size) noexcept {
    munmap(base, size);
}

}
#else
#include "generic/memory.h"
#endif

#endif
