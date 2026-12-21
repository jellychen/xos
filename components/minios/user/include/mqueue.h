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

/**
 * @brief Opens a named priority queue, optionally creating it atomically.
 * @param name Slash-prefixed single-component queue name.
 * @param flags Access and creation flags, followed by mode_t and an attribute pointer for O_CREAT.
 * @return New descriptor or minus one with errno set.
 */
mqd_t mq_open(const char* name, int flags, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases the descriptor and any notification attached through it.
 * @param queue Open queue descriptor.
 * @return Zero or minus one with errno set.
 */
int mq_close(mqd_t queue) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Removes the name while preserving already open descriptions.
 * @param name Slash-prefixed single-component queue name.
 * @return Zero or minus one with errno set.
 */
int mq_unlink(const char* name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Registers one empty-to-nonempty notification for the calling process.
 * @param queue Open queue descriptor.
 * @param event Signal or silent request, or null to withdraw.
 * @return Zero or minus one with errno set.
 */
int mq_notify(mqd_t queue, const struct sigevent* event) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads queue and description attributes atomically.
 * @param queue Open queue descriptor.
 * @param attr Receives the current flags, limits and occupancy.
 * @return Zero or minus one with errno set.
 */
int mq_getattr(mqd_t queue, struct mq_attr* attr) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes O_NONBLOCK on the shared open description.
 * @param queue Open queue descriptor.
 * @param attr Replacement blocking flags.
 * @param old Optional destination for all prior attributes.
 * @return Zero or minus one with errno set.
 */
int mq_setattr(mqd_t queue, const struct mq_attr* attr, struct mq_attr* old) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Inserts a record after earlier records of equal priority.
 * @param queue Open queue descriptor.
 * @param data Message bytes.
 * @param size Payload length in bytes.
 * @param priority Priority below MQ_PRIO_MAX.
 * @return Zero or minus one with errno set.
 */
int mq_send(mqd_t queue, const char* data, size_t size, unsigned priority) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Removes the oldest highest-priority record.
 * @param queue Open queue descriptor.
 * @param data Destination for a complete record.
 * @param size Buffer capacity, at least mq_msgsize bytes.
 * @param priority Optional priority destination.
 * @return Received byte count or minus one with errno set.
 */
ssize_t mq_receive(mqd_t queue, char* data, size_t size, unsigned* priority) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Inserts a record after earlier records of equal priority with a bounded wait.
 * @param queue Open queue descriptor.
 * @param data Message bytes.
 * @param size Payload length in bytes.
 * @param priority Priority below MQ_PRIO_MAX.
 * @param deadline Absolute CLOCK_REALTIME timeout when blocking.
 * @return Zero or minus one with errno set.
 */
int mq_timedsend(
    mqd_t                  queue,
    const char*            data,
    size_t                 size,
    unsigned               priority,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Removes the oldest highest-priority record with a bounded wait.
 * @param queue Open queue descriptor.
 * @param data Destination for a complete record.
 * @param size Buffer capacity, at least mq_msgsize bytes.
 * @param priority Optional priority destination.
 * @param deadline Absolute CLOCK_REALTIME timeout when blocking.
 * @return Received byte count or minus one with errno set.
 */
ssize_t mq_timedreceive(
    mqd_t                  queue,
    char*                  data,
    size_t                 size,
    unsigned*              priority,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
