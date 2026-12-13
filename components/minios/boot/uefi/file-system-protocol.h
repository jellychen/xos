/**
 * @file file-system-protocol.h
 * @brief UEFI protocol for opening the boot volume root.
 */

#ifndef MINIOS_BOOT_UEFI_FILE_SYSTEM_PROTOCOL_H
#define MINIOS_BOOT_UEFI_FILE_SYSTEM_PROTOCOL_H

#include "boot/uefi/file-protocol.h"

namespace XOS::MiniOS::Efi {

/**
 * @brief UEFI Simple File System protocol.
 */
struct FileSystemProtocol {
    /**
     * @brief Interface version.
     */
    uint64_t revision_;

    /**
     * @brief Opens the root directory of the firmware volume.
     */
    Status (*open_volume_)(FileSystemProtocol*, FileProtocol**);
};

constexpr Guid kFileSystemGuid{
    0x964e5b22,
    0x6459,
    0x11d2,
    {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};

}  // namespace XOS::MiniOS::Efi

#endif
