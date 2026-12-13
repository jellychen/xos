/**
 * @file configuration-entry.h
 * @brief One record in the UEFI configuration table array.
 */

#ifndef MINIOS_BOOT_UEFI_CONFIGURATION_ENTRY_H
#define MINIOS_BOOT_UEFI_CONFIGURATION_ENTRY_H

#include "boot/uefi/types.h"

namespace XOS::MiniOS::Efi {

/**
 * @brief Firmware-published table pointer with its format identifier.
 */
struct ConfigurationEntry {
    /**
     * @brief GUID identifying the table format.
     */
    Guid format_;

    /**
     * @brief Borrowed firmware table.
     */
    const void* address_;
};

constexpr Guid kDeviceTreeGuid{
    0xb1b621d5,
    0xf19c,
    0x41a5,
    {0x83, 0x0b, 0xd9, 0x15, 0x2c, 0x69, 0xaa, 0xe0}
};

}  // namespace XOS::MiniOS::Efi

#endif
