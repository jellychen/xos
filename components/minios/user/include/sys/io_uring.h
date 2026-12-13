/**
 * @file io_uring.h
 * @brief AArch64 user ABI for mapped submission and completion queues.
 */

#ifndef MINIOS_USER_SYS_IO_URING_H
#define MINIOS_USER_SYS_IO_URING_H

#include "user/include/features.h"
#include "abi/ring-sq-offsets.h"
#include "abi/ring-cq-offsets.h"
#include "abi/ring-submission.h"
#include "abi/ring-completion.h"

#include <stdint.h>

#define IORING_OFF_SQ_RING 0
#define IORING_OFF_CQ_RING 0x08000000
#define IORING_OFF_SQES 0x10000000
#define IORING_ENTER_GETEVENTS 1
#define IORING_SETUP_CQSIZE (1u << 3)
#define IORING_SETUP_CLAMP (1u << 4)
#define IORING_REGISTER_BUFFERS 0
#define IORING_UNREGISTER_BUFFERS 1
#define IORING_REGISTER_EVENTFD 4
#define IORING_UNREGISTER_EVENTFD 5
#define MINIOS_OP_READ_SNAPSHOT 240
#define IOSQE_IO_LINK (1u << 2)
#define IOSQE_IO_HARDLINK (1u << 3)
#define IORING_OP_READ_FIXED 4
#define IORING_OP_WRITE_FIXED 5
#define IORING_OP_ASYNC_CANCEL 14
#define IORING_OP_NOP 0
#define IORING_OP_FSYNC 3
#define IORING_OP_POLL_ADD 6
#define IORING_OP_POLL_REMOVE 7
#define IORING_OP_READ 22
#define IORING_OP_WRITE 23

/**
 * @brief Zero on input for the default setup. Kernel returns geometry and offsets.
 */
struct io_uring_params {
    /**
     * @brief Submission slots returned by setup.
     */
    uint32_t sq_entries;

    /**
     * @brief Requested or negotiated completion capacity.
     */
    uint32_t cq_entries;

    /**
     * @brief Queue creation options.
     */
    uint32_t flags;

    /**
     * @brief CPU selection slot for submission polling.
     */
    uint32_t sq_thread_cpu;

    /**
     * @brief Polling idle timeout in milliseconds.
     */
    uint32_t sq_thread_idle;

    /**
     * @brief Capabilities reported by the kernel.
     */
    uint32_t features;

    /**
     * @brief Descriptor slot for shared worker infrastructure.
     */
    uint32_t wq_fd;

    /**
     * @brief Reserved words that callers must clear.
     */
    uint32_t resv[3];

    /**
     * @brief Byte offsets within the submission mapping.
     */
    struct io_sqring_offsets sq_off;

    /**
     * @brief Byte offsets within the completion mapping.
     */
    struct io_cqring_offsets cq_off;
};

MINIOS_POSIX_STATIC_ASSERT(sizeof(struct io_uring_params) == 120, "ring setup layout");
MINIOS_POSIX_STATIC_ASSERT(sizeof(struct io_uring_sqe) == 64, "submission layout");
MINIOS_POSIX_STATIC_ASSERT(sizeof(struct io_uring_cqe) == 16, "completion layout");

MINIOS_POSIX_BEGIN
/**
 * @brief Registers writable vectors or an event counter for completion notifications.
 * @param fd Open ring.
 * @param opcode Register or unregister buffers or eventfd.
 * @param arg Array of iovecs or one int descriptor, null on unregister.
 * @param count Array length, zero on unregister.
 * @return Zero or -1 with errno set.
 */
int io_uring_register(int fd, unsigned opcode, const void* arg, unsigned count)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a ring with up to 32768 submission slots subject to available RAM.
 */
int io_uring_setup(unsigned entries, struct io_uring_params* parameters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Submits queued operations and optionally waits for completions.
 */
int io_uring_enter(
    int           fd,
    unsigned      submit,
    unsigned      minimum,
    unsigned      flags,
    const void*   mask,
    unsigned long mask_bytes) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
