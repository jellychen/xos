/**
 * @file elf.h
 * @brief ELF image loading into a newly allocated user address space.
 */

#ifndef MINIOS_PROCESS_ELF_H
#define MINIOS_PROCESS_ELF_H

#include "arch/arm64/mmu.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Loads a static AArch64 ELF executable with separate RW and RX pages.
 * @param space Empty user address space. The caller releases any pages on failure.
 * @param image Borrowed ELF image bytes.
 * @param size Total image bytes.
 * @param entry Receives the validated program entry address.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int
LoadElf(AddressSpace& space, const unsigned char* image, size_t size, uintptr_t& entry) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
