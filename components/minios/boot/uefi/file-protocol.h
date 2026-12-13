/**
 * @file file-protocol.h
 * @brief Read-only subset of the UEFI file protocol.
 */

#ifndef MINIOS_BOOT_UEFI_FILE_PROTOCOL_H
#define MINIOS_BOOT_UEFI_FILE_PROTOCOL_H

#include "boot/uefi/types.h"

namespace XOS::MiniOS::Efi {

/**
 * @brief UEFI file protocol through the position functions.
 */
struct FileProtocol {
    /**
     * @brief Interface version.
     */
    uint64_t revision_;

    /**
     * @brief Opens a path relative to this directory handle.
     */
    Status (*open_)(FileProtocol*, FileProtocol**, const char16_t*, uint64_t, uint64_t);

    /**
     * @brief Releases the firmware file handle.
     */
    Status (*close_)(FileProtocol*);

    /**
     * @brief Delete function slot, unused.
     */
    void* remove_;

    /**
     * @brief Reads into the caller buffer and reports bytes transferred.
     */
    Status (*read_)(FileProtocol*, size_t*, void*);

    /**
     * @brief Write function slot, unused.
     */
    void* write_;

    /**
     * @brief Queries the current byte position.
     */
    Status (*get_position_)(FileProtocol*, uint64_t*);

    /**
     * @brief Changes the byte position for the next transfer.
     */
    Status (*set_position_)(FileProtocol*, uint64_t);
};

}  // namespace XOS::MiniOS::Efi

#endif
