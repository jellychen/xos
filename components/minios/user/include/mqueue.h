/**
 * @file mqueue.h
 * @brief POSIX priority message queues backed by native descriptors.
 */
#ifndef MINIOS_USER_MQUEUE_H
#define MINIOS_USER_MQUEUE_H

#include "user/include/features.h"
#include "user/include/sys/types.h"

typedef int mqd_t;

/** @brief Per-open flags and shared queue capacity, record size and occupancy. */
struct mq_attr {
    long mq_flags;
    long mq_maxmsg;
    long mq_msgsize;
    long mq_curmsgs;
};

MINIOS_POSIX_BEGIN
mqd_t mq_open(const char* name, int flags, ...) MINIOS_POSIX_NOEXCEPT;
int mq_close(mqd_t queue) MINIOS_POSIX_NOEXCEPT;
int mq_unlink(const char* name) MINIOS_POSIX_NOEXCEPT;
int mq_send(mqd_t queue, const char* data, size_t size, unsigned priority) MINIOS_POSIX_NOEXCEPT;
ssize_t mq_receive(mqd_t queue, char* data, size_t size, unsigned* priority) MINIOS_POSIX_NOEXCEPT;
int mq_getattr(mqd_t queue, struct mq_attr* attr) MINIOS_POSIX_NOEXCEPT;
int mq_setattr(mqd_t queue, const struct mq_attr* attr, struct mq_attr* old) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
