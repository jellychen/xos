/**
 * @file virtio-block.h
 * @brief Sector I/O and cache synchronization for an optional Arm virt block device.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_BLOCK_H
#define MINIOS_DRIVERS_VIRTIO_BLOCK_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

// VirtIO block requests address the disk in 512-byte sectors.
constexpr unsigned kSectorBytes = 512;

/**
 * @brief Probes for a writable modern VirtIO block device with flush support.
 */
void InitializeBlockDevice() noexcept;

/**
 * @brief Reports usable disk capacity.
 * @return Number of 512-byte sectors, or zero without a compatible device.
 */
[[nodiscard]] uint64_t GetBlockCapacity() noexcept;

/**
 * @brief Transfers a contiguous sequence of disk sectors.
 * @param sector First sector number.
 * @param buffer Writable destination for reads or readable source for writes.
 * @param count Number of sectors in the buffer.
 * @param write True for disk writes, false for disk reads.
 * @return True if the complete request succeeded.
 */
[[nodiscard]] bool
TransferBlocks(uint64_t sector, void* buffer, unsigned count, bool write) noexcept;

/**
 * @brief Flushes the backing disk cache.
 * @return True on a successful flush.
 */
[[nodiscard]] bool FlushBlockDevice() noexcept;

/**
 * @brief Deasserts the block device IRQ when the vector belongs to it.
 * @param interrupt Active GIC interrupt ID.
 */
void AcknowledgeBlockDevice(unsigned interrupt) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
