/**
 * @file ring-sq-offsets.h
 * @brief AArch64 mapped queue layout for io_sqring_offsets.
 */

#ifndef MINIOS_ABI_RING_SQ_OFFSETS_H
#define MINIOS_ABI_RING_SQ_OFFSETS_H

#include <stdint.h>

/**
 * @brief Byte offsets into the shared submission control page.
 */
struct io_sqring_offsets {
    /**
     * @brief Byte offset of the next submission to consume.
     */
    uint32_t head;

    /**
     * @brief Byte offset of the producer position.
     */
    uint32_t tail;

    /**
     * @brief Byte offset of the wraparound index mask.
     */
    uint32_t ring_mask;

    /**
     * @brief Byte offset of the submission capacity.
     */
    uint32_t ring_entries;

    /**
     * @brief Byte offset of submission queue status bits.
     */
    uint32_t flags;

    /**
     * @brief Byte offset of the rejected submission counter.
     */
    uint32_t dropped;

    /**
     * @brief Byte offset of the submission index array.
     */
    uint32_t array;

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
