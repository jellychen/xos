/**
 * @file virtio-input.h
 * @brief VirtIO MMIO input transport for the Arm virt keyboard and tablet.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_INPUT_H
#define MINIOS_DRIVERS_VIRTIO_INPUT_H

#include "abi/input-event.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Finds VirtIO input devices and enables their event queues and interrupts.
 */
[[nodiscard]] bool InitializeVirtioInput() noexcept;

/**
 * @brief Acknowledges a VirtIO input interrupt without touching application state.
 * @param interrupt GIC interrupt ID received from the CPU interface.
 */
[[nodiscard]] bool AcknowledgeVirtioInput(unsigned interrupt) noexcept;

/**
 * @brief Tests whether an IRQ belongs to an attached input device.
 */
[[nodiscard]] bool IsVirtioInputInterrupt(unsigned interrupt) noexcept;

/**
 * @brief Reads up to capacity events while safely recycling device descriptors.
 * @param events Writable event destinations.
 * @param capacity Maximum events to consume from device rings.
 * @return Number of events copied.
 */
[[nodiscard]] unsigned ReadVirtioInput(InputEvent* events, unsigned capacity) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
