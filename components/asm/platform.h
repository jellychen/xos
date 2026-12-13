/**
 * @file platform.h
 * @brief Provides one executable memory interface for all instruction encoders.
 */

#ifndef XOS_ASM_PLATFORM_H
#define XOS_ASM_PLATFORM_H

#include "asm.h"

namespace XOS::ASM::Platform {

/**
 * @brief Allocates, copies and seals a complete native function.
 * @param bytes Trusted position-independent machine code borrowed until return.
 * @return Move-only page owner. Check GetStatus before borrowing an entry.
 * @details No writable view escapes. Destroy the owner only after all calls finish.
 */
[[nodiscard]] Code Allocate(std::span<const std::uint8_t> bytes) noexcept;

}

#endif
