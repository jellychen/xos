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
    uint32_t head, tail, ring_mask, ring_entries, flags, dropped, array, resv1;
    uint64_t user_addr;
};

#endif
