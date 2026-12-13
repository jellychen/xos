/**
 * @file ring-completion.h
 * @brief AArch64 mapped queue layout for io_uring_cqe.
 */

#ifndef MINIOS_ABI_RING_COMPLETION_H
#define MINIOS_ABI_RING_COMPLETION_H

#include <stdint.h>

/**
 * @brief Completion cookie, result or negative errno, and optional flags.
 */
struct io_uring_cqe {
    /**
     * @brief Opaque token copied from the submitted operation.
     */
    uint64_t user_data;

    /**
     * @brief Operation result or negative error code.
     */
    int32_t res;

    /**
     * @brief Completion attributes interpreted by the consumer.
     */
    uint32_t flags;
};

#endif
