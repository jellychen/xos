/**
 * @file epoll.h
 * @brief AArch64 event notification interface.
 */

#ifndef MINIOS_USER_SYS_EPOLL_H
#define MINIOS_USER_SYS_EPOLL_H
#include "abi/epoll-params.h"
#include "user/include/signal.h"
#include "user/include/time.h"

#include <stdint.h>

#define EPOLL_CLOEXEC 0x80000
#define EPOLL_CTL_ADD 1
#define EPOLL_CTL_DEL 2
#define EPOLL_CTL_MOD 3
#define EPOLLIN 0x001
#define EPOLLPRI 0x002
#define EPOLLOUT 0x004
#define EPOLLERR 0x008
#define EPOLLHUP 0x010
#define EPOLLRDNORM 0x040
#define EPOLLRDBAND 0x080
#define EPOLLWRNORM 0x100
#define EPOLLWRBAND 0x200
#define EPOLLMSG 0x400
#define EPOLLRDHUP 0x2000
#define EPOLLEXCLUSIVE (1u << 28)
#define EPOLLWAKEUP (1u << 29)
#define EPOLLONESHOT (1u << 30)
#define EPOLLET (1u << 31)

/**
 * @brief Opaque application data copied unchanged on delivery.
 */
typedef union epoll_data {
    /**
     * @brief Application pointer carried unchanged through delivery.
     */
    void* ptr;

    /**
     * @brief Descriptor view of the application token.
     */
    int fd;

    /**
     * @brief Unsigned 32-bit view of the token.
     */
    uint32_t u32;

    /**
     * @brief Unsigned 64-bit view of the token.
     */
    uint64_t u64;
} epoll_data_t;

/**
 * @brief Naturally aligned compatibility AArch64 event record.
 */
struct epoll_event {
    /**
     * @brief Requested interest or delivered readiness bits.
     */
    uint32_t events;

    /**
     * @brief Opaque application token returned with the event.
     */
    epoll_data_t data;
};

MINIOS_POSIX_STATIC_ASSERT(sizeof(struct epoll_event) == 16, "AArch64 epoll ABI");

MINIOS_POSIX_BEGIN
/**
 * @brief Opens a readiness set with a positive legacy size hint.
 */
int epoll_create(int size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Opens a readiness set with optional close-on-exec.
 */
int epoll_create1(int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Registers, modifies or removes a descriptor.
 */
int epoll_ctl(int epfd, int operation, int fd, struct epoll_event* event) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Retrieves events, waiting up to the millisecond timeout.
 */
int epoll_wait(int epfd, struct epoll_event* events, int count, int timeout) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits with an atomic temporary signal mask.
 */
int epoll_pwait(int epfd, struct epoll_event* events, int count, int timeout, const sigset_t* mask)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits with a relative timespec and optional signal mask.
 */
int epoll_pwait2(
    int                    epfd,
    struct epoll_event*    events,
    int                    count,
    const struct timespec* timeout,
    const sigset_t*        mask) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
