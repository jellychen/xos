/**
 * @file virtio-input.h
 * @brief VirtIO MMIO input transport for the Arm virt keyboard and tablet.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_INPUT_H
#define MINIOS_DRIVERS_VIRTIO_INPUT_H

#include "drivers/driver.h"

#include "abi/input-event.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Built-in modern VirtIO input driver.
 */
extern const Driver kVirtioInput;

/**
 * @brief Tests for any usable input queue.
 * @return True when a device can produce events.
 */
[[nodiscard]] bool HasVirtioInput() noexcept;

/**
 * @brief Reads up to capacity events while safely recycling device descriptors.
 * @param events Writable event destinations.
 * @param capacity Maximum events to consume from device rings.
 * @return Number of events copied.
 */
[[nodiscard]] unsigned ReadVirtioInput(InputEvent* events, unsigned capacity) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
