/**
 * @file boot-info.h
 * @brief Optional UEFI handoff registers shared by the loader and Arm64 entry.
 */

#ifndef MINIOS_ARCH_ARM64_BOOT_INFO_H
#define MINIOS_ARCH_ARM64_BOOT_INFO_H

/*
 * The loader passes x0 = copied FDT, x1 = tag, x2 = readable FDT bytes.
 */
#define MINIOS_UEFI_BOOT_TAG 0x314946454f494e4d

#if !defined(__ASSEMBLER__)
#include <stddef.h>
#include <stdint.h>

/**
 * @brief Records the loader-supplied FDT before platform initialization.
 * @param tree Physical address of a copied device tree, when tagged.
 * @param tag Handoff discriminator supplied by the loader.
 * @param bytes Readable byte count at tree.
 */
extern "C" void MiniOSArm64BootInfo(uintptr_t tree, uint64_t tag, size_t bytes) noexcept;

namespace XOS::MiniOS::Detail {

/**
 * @brief Tests whether the current boot used the EFI entry path.
 * @return True when the loader supplied a valid handoff envelope.
 */
[[nodiscard]] bool IsUefiBoot() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
#endif
