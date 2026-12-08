/**
 * @file virtio-rng.h
 * @brief Host-backed entropy input through a modern VirtIO MMIO device.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_RNG_H
#define MINIOS_DRIVERS_VIRTIO_RNG_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Discovers the optional entropy device and requests the first buffer.
 */
void InitializeEntropy() noexcept;

/**
 * @brief Reads entropy directly from the device.
 * @param output Writable kernel buffer.
 * @param length Requested number of bytes, at most 256.
 * @param wait True to sleep until the request can complete.
 * @return Number of bytes read or a negative ABI error.
 */
[[nodiscard]] int ReadEntropy(uint8_t* output, size_t length, bool wait) noexcept;

/**
 * @brief Clears a matching entropy device interrupt before GIC completion.
 * @param interrupt Active GIC interrupt ID.
 */
void AcknowledgeEntropy(unsigned interrupt) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
