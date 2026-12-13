/**
 * @file text-output.h
 * @brief UEFI text output methods used by loader diagnostics.
 */

#ifndef MINIOS_BOOT_UEFI_TEXT_OUTPUT_H
#define MINIOS_BOOT_UEFI_TEXT_OUTPUT_H

#include "boot/uefi/types.h"

namespace XOS::MiniOS::Efi {

/**
 * @brief Initial slots of EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL.
 */
struct TextOutput {
    /**
     * @brief Reset function slot, unused.
     */
    void* reset_;

    /**
     * @brief Writes a terminated UTF-16 string to the firmware console.
     */
    Status (*write_)(TextOutput*, const char16_t*);
};

}  // namespace XOS::MiniOS::Efi

#endif
