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
    /**
     * @brief Operation selector defining the remaining arguments.
     */
    uint8_t opcode;

    /**
     * @brief Submission modifiers including link semantics.
     */
    uint8_t flags;

    /**
     * @brief Requested I/O scheduling priority.
     */
    uint16_t ioprio;

    /**
     * @brief Target descriptor for file operations.
     */
    int32_t fd;

    /**
     * @brief File position in bytes for positioned operations.
     */
    uint64_t off;

    /**
     * @brief User buffer address or operation-specific token.
     */
    uint64_t addr;

    /**
     * @brief Requested transfer size in bytes for data operations.
     */
    uint32_t len;

    union {
        /**
         * @brief Read or write modifiers for data operations.
         */
        uint32_t rw_flags;

        /**
         * @brief Extended event mask for poll submissions.
         */
        uint32_t poll32_events;

        /**
         * @brief Narrow view of the poll event mask.
         */
        uint16_t poll_events;
    };

    /**
     * @brief Opaque identifier returned with the completion.
     */
    uint64_t user_data;

    /**
     * @brief Registered buffer slot for fixed transfers.
     */
    uint16_t buf_index;

    /**
     * @brief Optional credential selector, zero for the default.
     */
    uint16_t personality;

    /**
     * @brief Input descriptor slot reserved for splice operations.
     */
    int32_t splice_fd_in;

    /**
     * @brief Third address slot for operations with extra arguments.
     */
    uint64_t addr3;

    /**
     * @brief Unused ABI space that callers must clear.
     */
    uint64_t reserved;
};

#endif
