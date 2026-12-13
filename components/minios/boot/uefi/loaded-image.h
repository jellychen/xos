/**
 * @file loaded-image.h
 * @brief Initial fields of EFI_LOADED_IMAGE_PROTOCOL.
 */

#ifndef MINIOS_BOOT_UEFI_LOADED_IMAGE_H
#define MINIOS_BOOT_UEFI_LOADED_IMAGE_H

#include "boot/uefi/types.h"

namespace XOS::MiniOS::Efi {

/**
 * @brief Identifies the device from which firmware launched the loader.
 */
struct LoadedImage {
    /**
     * @brief Interface version.
     */
    uint32_t revision_;

    /**
     * @brief Firmware caller.
     */
    Handle parent_;

    /**
     * @brief EFI_SYSTEM_TABLE.
     */
    void* system_;

    /**
     * @brief Device exposing the boot volume protocol.
     */
    Handle device_;
};

static_assert(offsetof(LoadedImage, device_) == 24);
constexpr Guid kLoadedImageGuid{
    0x5b1b31a1,
    0x9562,
    0x11d2,
    {0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};

}  // namespace XOS::MiniOS::Efi

#endif
