/**
 * @file memory.h
 * @brief Publishes Windows code through VirtualProtect.
 */

#ifndef XOS_ASM_PLATFORM_WINDOWS_MEMORY_H
#define XOS_ASM_PLATFORM_WINDOWS_MEMORY_H

#include "../../asm.h"

#include <cstring>

#include <windows.h>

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
    base            = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!base) {
        if (GetLastError() == ERROR_NOT_ENOUGH_MEMORY) {
            return Status::OUT_OF_MEMORY;
        }
        return Status::UNSUPPORTED;
    }
    std::memcpy(base, bytes.data(), size);

    /*
     * The old protection is mandatory even though the page is never reopened.
     */
    DWORD previous = 0;
    if (!VirtualProtect(base, size, PAGE_EXECUTE_READ, &previous)) {
        return Status::UNSUPPORTED;
    }
    return FlushInstructionCache(GetCurrentProcess(), base, size) ? Status::READY
                                                                  : Status::CACHE_ERROR;
}

/**
 * @brief Releases a private mapping after its final use.
 * @param base Non-null mapping base.
 * @param size Original mapping size in bytes.
 */
inline void ReleaseCode(void* base, [[maybe_unused]] std::size_t size) noexcept {
    VirtualFree(base, 0, MEM_RELEASE);
}

}

#endif
