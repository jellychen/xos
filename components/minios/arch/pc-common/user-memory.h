/**
 * @file user-memory.h
 * @brief PC paging setup for the isolated user virtual address window.
 */

#ifndef MINIOS_ARCH_PC_COMMON_USER_MEMORY_H
#define MINIOS_ARCH_PC_COMMON_USER_MEMORY_H

#include "arch/foreground.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Enables an initially empty user mapping while retaining supervisor kernel access.
 * @return True when the required paging protections are available.
 */
[[nodiscard]] bool InitializePcUserMemory() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
