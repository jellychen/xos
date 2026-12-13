/**
 * @file system-table.h
 * @brief UEFI system table fields needed to find boot services and the device tree.
 */

#ifndef MINIOS_BOOT_UEFI_SYSTEM_TABLE_H
#define MINIOS_BOOT_UEFI_SYSTEM_TABLE_H

#include "boot/uefi/boot-services.h"

namespace XOS::MiniOS::Efi {

struct ConfigurationEntry;
struct TextOutput;

/**
 * @brief Firmware-owned system table passed to EfiMain.
 */
struct SystemTable {
    /**
     * @brief EFI_TABLE_HEADER (24 bytes).
     */
    uint64_t header_[3];

    /**
     * @brief Firmware vendor string.
     */
    char16_t* vendor_;

    /**
     * @brief Firmware vendor revision.
     */
    uint32_t revision_;

    /**
     * @brief Standard input device.
     */
    Handle input_handle_;

    /**
     * @brief Standard input protocol.
     */
    void* input_;

    /**
     * @brief Standard output device.
     */
    Handle output_handle_;

    /**
     * @brief Standard text output protocol.
     */
    TextOutput* output_;

    /**
     * @brief Standard error device.
     */
    Handle error_handle_;

    /**
     * @brief Standard error protocol.
     */
    TextOutput* error_;

    /**
     * @brief Runtime services, unused by the loader.
     */
    void* runtime_;

    /**
     * @brief Borrowed services valid until ExitBootServices succeeds.
     */
    BootServices* boot_;

    /**
     * @brief Number of firmware-supplied configuration entries.
     */
    size_t table_count_;

    /**
     * @brief Firmware configuration entry array.
     */
    const ConfigurationEntry* configuration_;
};

static_assert(offsetof(SystemTable, boot_) == 96);
static_assert(offsetof(SystemTable, configuration_) == 112);

}  // namespace XOS::MiniOS::Efi

#endif
