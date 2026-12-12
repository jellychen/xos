/**
 * @file virtio-mmio.h
 * @brief Modern little-endian VirtIO transport shared by split-ring drivers.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_MMIO_H
#define MINIOS_DRIVERS_VIRTIO_MMIO_H

#include "drivers/device.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Negotiates VERSION_1 and registers a managed transport reset before queue setup.
 * @param device Enumerated MMIO transport.
 * @param required Mandatory low feature bits.
 * @param forbidden Low feature bits incompatible with this driver.
 * @param optional Optional low feature bits, replaced with the accepted subset.
 * @return True if the requested features were accepted.
 */
[[nodiscard]] bool BeginVirtio(
    Device&   device,
    uint32_t  required  = 0,
    uint32_t  forbidden = 0,
    uint32_t* optional  = nullptr) noexcept;

/**
 * @brief Publishes configured queues and enables the dedicated interrupt.
 * @param device Successfully negotiated device with all rings ready.
 */
void StartVirtio(Device& device) noexcept;

/**
 * @brief Clears outstanding transport notifications before controller completion.
 * @param device Bound device selected by the board IRQ mapping.
 */
void AcknowledgeVirtio(Device& device) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
