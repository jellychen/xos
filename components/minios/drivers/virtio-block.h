/**
 * @file virtio-block.h
 * @brief Sector I/O and cache synchronization for an optional Arm virt block device.
 */

#ifndef MINIOS_DRIVERS_VIRTIO_BLOCK_H
#define MINIOS_DRIVERS_VIRTIO_BLOCK_H

#include "drivers/driver.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief One page owned by the block driver from enqueue through collection.
 * @details Cancellation clears the caller cookie without freeing in-flight DMA.
 */
struct BlockRead {
    /**
     * @brief Software queue link, optional consumer and sector range.
     */
    BlockRead* next_;

    /**
     * @brief Opaque completion context supplied by the submitter.
     */
    void* cookie_;

    /**
     * @brief First sector requested on the device.
     */
    uint64_t sector_;

    /**
     * @brief Number of consecutive sectors to transfer.
     */
    unsigned sectors_;

    /**
     * @brief Payload position within the window, file position and completion status.
     */
    unsigned start_;

    /**
     * @brief File byte offset used to validate the completed snapshot read.
     */
    unsigned offset_;

    /**
     * @brief True when the device completed the transfer successfully.
     */
    bool success_;

    /**
     * @brief Private sector window, never directly mapped into a process.
     */
    alignas(16) uint8_t bytes_[3584];
};

static_assert(sizeof(BlockRead) <= 4096);

/**
 * @brief Queues a validated read on the next transport queue.
 * @param read Exclusive coherent page, retained until completion on success.
 * @return False if the device or range is unavailable.
 */
[[nodiscard]] bool QueueBlockRead(BlockRead& read) noexcept;

/**
 * @brief Collects one completed read, reclaiming cancelled pages internally.
 * @return Completed page owned by the caller, or null when no result is ready.
 */
[[nodiscard]] BlockRead* CollectBlockRead() noexcept;

/**
 * @brief Prints asynchronous completion counts in device queue order.
 */
void PrintBlockQueues() noexcept;

/*
 * VirtIO block requests address the disk in 512-byte sectors.
 */
constexpr unsigned kSectorBytes = 512;

/**
 * @brief Built-in modern VirtIO block driver.
 */
extern const Driver kVirtioBlock;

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

}  // namespace XOS::MiniOS::Detail

#endif
