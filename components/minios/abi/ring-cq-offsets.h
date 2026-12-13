/**
 * @file ring-cq-offsets.h
 * @brief AArch64 mapped queue layout for io_cqring_offsets.
 */

#ifndef MINIOS_ABI_RING_CQ_OFFSETS_H
#define MINIOS_ABI_RING_CQ_OFFSETS_H

#include <stdint.h>

/**
 * @brief Byte offsets into the shared completion page.
 */
struct io_cqring_offsets {
    /**
     * @brief Byte offset of the consumer position.
     */
    uint32_t head;

    /**
     * @brief Byte offset of the published completion position.
     */
    uint32_t tail;

    /**
     * @brief Byte offset of the wraparound index mask.
     */
    uint32_t ring_mask;

    /**
     * @brief Byte offset of the completion capacity.
     */
    uint32_t ring_entries;

    /**
     * @brief Byte offset of the overflow counter.
     */
    uint32_t overflow;

    /**
     * @brief Byte offset of the first completion entry.
     */
    uint32_t cqes;

    /**
     * @brief Byte offset of completion queue status bits.
     */
    uint32_t flags;

    /**
     * @brief Reserved for ABI growth, kept zero.
     */
    uint32_t resv1;

    /**
     * @brief Optional user address for externally supplied ring memory.
     */
    uint64_t user_addr;
};

#endif
