/**
 * @file virtio-rng.h
 * @brief Host-backed entropy input through a modern VirtIO MMIO device.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_RNG_H
#define MINIOS_DRIVERS_VIRTIO_RNG_H

#include "drivers/driver.h"

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Built-in modern VirtIO rng driver.
 */
extern const Driver kVirtioRng;

/**
 * @brief Reads entropy directly from the device.
 * @param output Writable kernel buffer.
 * @param length Requested number of bytes, at most 256.
 * @param wait True to sleep until the request can complete.
 * @return Number of bytes read or a negative ABI error.
 */
[[nodiscard]] int ReadEntropy(uint8_t* output, size_t length, bool wait) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
