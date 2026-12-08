/**
 * @file entropy.h
 * @brief Checked syscall access to kernel-provided entropy.
 */

#ifndef MINIOS_PROCESS_ENTROPY_H
#define MINIOS_PROCESS_ENTROPY_H

#include "arch/arm64/mmu.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Copies fresh entropy into a writable user range.
 * @param space Calling address space.
 * @param output User buffer address.
 * @param length Maximum number of requested bytes.
 * @param wait True to wait for the device.
 * @param exact True to require the complete request with the 256-byte getentropy limit.
 * @return Byte count, or a negated ABI error.
 */
[[nodiscard]] int CopyEntropyToUser(
    AddressSpace& space,
    uintptr_t     output,
    size_t        length,
    bool          wait,
    bool          exact) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
