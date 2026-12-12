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
    uint32_t head, tail, ring_mask, ring_entries, overflow, cqes, flags, resv1;
    uint64_t user_addr;
};

#endif
