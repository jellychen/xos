/**
 * @file memory.h
 * @brief Reports unsupported mappings without requiring system headers.
 */

#ifndef XOS_ASM_PLATFORM_GENERIC_MEMORY_H
#define XOS_ASM_PLATFORM_GENERIC_MEMORY_H

#include "../../asm.h"

namespace XOS::ASM::Detail {

/**
 * @brief Declines publication without inspecting the input.
 * @param base Unchanged null mapping base.
 * @param bytes Native function borrowed during publication.
 * @return UNSUPPORTED for every request.
 */
[[nodiscard]] inline Status MapCode(
    [[maybe_unused]] void*&                        base,
    [[maybe_unused]] std::span<const std::uint8_t> bytes) noexcept {
    return Status::UNSUPPORTED;
}

/**
 * @brief Completes cleanup without system calls.
 * @param base Non-null mapping base.
 * @param size Original mapping size in bytes.
 */
inline void ReleaseCode([[maybe_unused]] void* base, [[maybe_unused]] std::size_t size) noexcept {
}

}

#endif
