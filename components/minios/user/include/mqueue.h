/**
 * @file mqueue.h
 * @brief POSIX priority message queues backed by native descriptors.
 */

#ifndef MINIOS_USER_MQUEUE_H
#define MINIOS_USER_MQUEUE_H

#include "user/include/features.h"
#include "user/include/sys/types.h"
#include "user/include/timespec.h"
#include "user/include/signal-types.h"

typedef int mqd_t;

/**
 * @brief Per-open flags and shared queue capacity, record size and occupancy.
 */
struct mq_attr {
    /**
     * @brief Queue descriptor status bits controlling blocking.
     */
    long mq_flags;

    /**
     * @brief Maximum messages allowed in the queue.
     */
    long mq_maxmsg;

    /**
     * @brief Largest message length in bytes.
     */
    long mq_msgsize;

    /**
     * @brief Number of messages waiting for receipt.
     */
    long mq_curmsgs;
};

MINIOS_POSIX_BEGIN
mqd_t mq_open(const char* name, int flags, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Register one empty-to-nonempty notification or cancel with a null event.
 */
int mq_notify(mqd_t queue, const struct sigevent* event) MINIOS_POSIX_NOEXCEPT;
int mq_close(mqd_t queue) MINIOS_POSIX_NOEXCEPT;
int mq_unlink(const char* name) MINIOS_POSIX_NOEXCEPT;
int mq_send(mqd_t queue, const char* data, size_t size, unsigned priority) MINIOS_POSIX_NOEXCEPT;
ssize_t mq_receive(mqd_t queue, char* data, size_t size, unsigned* priority) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Block only until the absolute realtime deadline if the queue is full or empty.
 */
int mq_timedsend(
    mqd_t                  queue,
    const char*            data,
    size_t                 size,
    unsigned               priority,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;
ssize_t mq_timedreceive(
    mqd_t                  queue,
    char*                  data,
    size_t                 size,
    unsigned*              priority,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;
int mq_getattr(mqd_t queue, struct mq_attr* attr) MINIOS_POSIX_NOEXCEPT;
int mq_setattr(mqd_t queue, const struct mq_attr* attr, struct mq_attr* old) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
