/**
 * @file boot-services.h
 * @brief Firmware service table through ExitBootServices, using UEFI slot order.
 */

#ifndef MINIOS_BOOT_UEFI_BOOT_SERVICES_H
#define MINIOS_BOOT_UEFI_BOOT_SERVICES_H

#include "boot/uefi/types.h"

namespace XOS::MiniOS::Efi {

/**
 * @brief UEFI service slots used by the boot application.
 */
struct BootServices {
    /**
     * @brief EFI_TABLE_HEADER (24 bytes).
     */
    uint64_t header_[3];

    /**
     * @brief RaiseTPL and RestoreTPL.
     */
    void* tpl_slots_[2];

    /**
     * @brief Allocates contiguous firmware pages and returns their physical base.
     */
    Status (*allocate_pages_)(uint32_t, uint32_t, size_t, uint64_t*);

    /**
     * @brief Returns pages previously claimed from firmware.
     */
    Status (*free_pages_)(uint64_t, size_t);

    /**
     * @brief Retrieves the descriptor map and key needed to leave boot services.
     */
    Status (*get_memory_map_)(size_t*, void*, size_t*, size_t*, uint32_t*);

    /**
     * @brief Allocates a byte-sized buffer from the firmware pool.
     */
    Status (*allocate_pool_)(uint32_t, size_t, void**);

    /**
     * @brief Releases storage obtained from the firmware pool.
     */
    Status (*free_pool_)(void*);

    /**
     * @brief CreateEvent through Reinstall/UninstallProtocolInterface.
     */
    void* event_and_protocol_slots_[9];

    /**
     * @brief Resolves a protocol interface for a firmware handle.
     */
    Status (*handle_protocol_)(Handle, const Guid*, void**);

    /**
     * @brief Reserved through UnloadImage; ExitBootServices follows.
     */
    void* image_slots_[9];

    /**
     * @brief Ends boot services using the latest map key.
     */
    Status (*exit_boot_services_)(Handle, size_t);
};

static_assert(offsetof(BootServices, allocate_pages_) == 40);
static_assert(offsetof(BootServices, get_memory_map_) == 56);
static_assert(offsetof(BootServices, handle_protocol_) == 152);
static_assert(offsetof(BootServices, exit_boot_services_) == 232);

}  // namespace XOS::MiniOS::Efi

#endif
