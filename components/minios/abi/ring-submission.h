/**
 * @file ring-submission.h
 * @brief AArch64 mapped queue layout for io_uring_sqe.
 */
#ifndef MINIOS_ABI_RING_SUBMISSION_H
#define MINIOS_ABI_RING_SUBMISSION_H

#include <stdint.h>

/**
 * @brief One operation. Fields unused by the selected opcode should be zero.
 */
struct io_uring_sqe {
    uint8_t  opcode, flags;
    uint16_t ioprio;
    int32_t  fd;
    uint64_t off, addr;
    uint32_t len;

    union {
        uint32_t rw_flags;
        uint32_t poll32_events;
        uint16_t poll_events;
    };

    uint64_t user_data;
    uint16_t buf_index, personality;
    int32_t  splice_fd_in;
    uint64_t addr3, reserved;
};

#endif
