/**
 * @file payload-header.h
 * @brief Header of the fixed-address MiniOS kernel file on the EFI partition.
 */

#ifndef MINIOS_BOOT_UEFI_PAYLOAD_HEADER_H
#define MINIOS_BOOT_UEFI_PAYLOAD_HEADER_H

#include "boot/uefi/types.h"

namespace XOS::MiniOS::Efi {

constexpr uint64_t kPayloadMagic = 0x31594150494e494dull;  // "MINIPAY1"

/**
 * @brief Eight-byte signature and two little-endian fields emitted by the image packer.
 */
struct PayloadHeader {
    /**
     * @brief MiniOS flat-kernel payload format.
     */
    uint64_t magic_;

    /**
     * @brief Exact number of file-backed kernel bytes.
     */
    uint32_t bytes_;

    /**
     * @brief CRC-32 of the kernel bytes following this header.
     */
    uint32_t checksum_;
};

static_assert(sizeof(PayloadHeader) == 16);

}  // namespace XOS::MiniOS::Efi

#endif
