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
    uint64_t user_data;
    int32_t  res;
    uint32_t flags;
};

#endif
