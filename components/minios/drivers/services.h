/**
 * @file services.h
 * @brief Version one of the freestanding platform driver service table.
 */

#ifndef MINIOS_DRIVERS_SERVICES_H
#define MINIOS_DRIVERS_SERVICES_H

#include "compat/driver/include/driver/channel.h"
#include "compat/driver/include/driver/interrupt.h"
#include "compat/driver/include/driver/dma-mapping.h"
#include "compat/driver/include/driver/io.h"
#include "compat/driver/include/driver/slab.h"

namespace XOS::MiniOS {

/**
 * @brief Kernel-owned function pointers borrowed for the binding lifetime.
 */
struct DriverServices {
    /**
     * @brief Allocates zeroed, aligned per-device memory.
     */
    decltype(&devm_kzalloc) allocate_ = devm_kzalloc;

    /**
     * @brief Attaches a destructor to the binding.
     */
    decltype(&devm_add_action_or_reset) cleanup_ = devm_add_action_or_reset;

    /**
     * @brief Registers a synchronous device command handler.
     */
    decltype(&minios_set_command) channel_ = minios_set_command;

    /**
     * @brief Gets a mapped register bank and its declared extent.
     */
    decltype(&devm_platform_get_and_ioremap_resource) map_ = devm_platform_get_and_ioremap_resource;

    /**
     * @brief Reads a little-endian 32-bit register with device ordering.
     */
    decltype(&readl) read_ = readl;

    /**
     * @brief Writes a little-endian 32-bit register with device ordering.
     */
    decltype(&writel) write_ = writel;

    /**
     * @brief Retrieves a board-assigned interrupt number.
     */
    decltype(&platform_get_irq) irq_ = platform_get_irq;

    /**
     * @brief Requests the exclusive interrupt until rollback or removal.
     */
    decltype(&devm_request_irq) request_ = devm_request_irq;

    /**
     * @brief Reserves a coherent buffer returned on detach.
     */
    decltype(&dmam_alloc_coherent) dma_ = dmam_alloc_coherent;
};

/**
 * @brief Entry shared by built-in and separately loaded platform drivers.
 */
using DriverEntry = int (*)(platform_device&, const DriverServices&) noexcept;

}  // namespace XOS::MiniOS

#endif
