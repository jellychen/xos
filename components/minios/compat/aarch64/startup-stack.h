/**
 * @file startup-stack.h
 * @brief compatibility AArch64 ELF entry frame for standard libc startup.
 */

#ifndef MINIOS_COMPAT_AARCH64_STARTUP_STACK_H
#define MINIOS_COMPAT_AARCH64_STARTUP_STACK_H

#include "arch/arm64/user-context.h"
#include "process/elf.h"
#include "process/startup.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Writes argc, argv, envp and the ELF auxiliary vector for a compatibility executable.
 * @param space Inactive destination address space with an allocated user stack.
 * @param frame Output ELF entry context.
 * @param top Initial stack top before any startup data.
 * @param image Validated ELF program header metadata.
 * @param startup Bounded kernel copy of argument and environment strings.
 * @return Zero, or a negative ABI error without publishing the frame.
 */
[[nodiscard]] int BuildCompatStack(
    AddressSpace&   space,
    UserContext&    frame,
    uintptr_t       top,
    const ElfImage& image,
    const Startup&  startup) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
