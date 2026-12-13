/**
 * @file event.h
 * @brief Native MiniOS event queues and change records.
 */

#ifndef MINIOS_USER_SYS_EVENT_H
#define MINIOS_USER_SYS_EVENT_H

#include "user/include/time.h"

#include <stdint.h>

#define EVFILT_READ (-1)
#define EVFILT_WRITE (-2)
#define EVFILT_VNODE (-4)
#define EVFILT_TIMER (-7)
#define EVFILT_USER (-10)

#define EV_ADD 0x0001
#define EV_DELETE 0x0002
#define EV_ENABLE 0x0004
#define EV_DISABLE 0x0008
#define EV_ONESHOT 0x0010
#define EV_CLEAR 0x0020
#define EV_RECEIPT 0x0040
#define EV_DISPATCH 0x0080
#define EV_ERROR 0x4000
#define EV_EOF 0x8000

#define NOTE_DELETE 0x01
#define NOTE_WRITE 0x02
#define NOTE_EXTEND 0x04
#define NOTE_RENAME 0x20

#define NOTE_SECONDS 0x01
#define NOTE_USECONDS 0x02
#define NOTE_NSECONDS 0x04
#define NOTE_FFNOP 0u
#define NOTE_FFAND 0x40000000u
#define NOTE_FFOR 0x80000000u
#define NOTE_FFCOPY 0xc0000000u
#define NOTE_FFCTRLMASK 0xc0000000u
#define NOTE_FFLAGSMASK 0x00ffffffu
#define NOTE_TRIGGER 0x01000000u

/**
 * @brief A registration is identified by its ident and filter pair.
 */
struct kevent {
    /**
     * @brief Descriptor or application identifier selecting the event source.
     */
    uintptr_t ident;

    /**
     * @brief Filter interpreting the identifier and event data.
     */
    int16_t filter;

    /**
     * @brief Registration actions and returned status.
     */
    uint16_t flags;

    /**
     * @brief Filter-specific options or reported conditions.
     */
    uint32_t fflags;

    /**
     * @brief Filter-specific quantity such as readable bytes.
     */
    intptr_t data;

    /**
     * @brief Application pointer returned with the event.
     */
    void* udata;
};

/**
 * @brief Initializes one record, evaluating each argument once.
 */
static inline void MiniOSEventSet(
    struct kevent* event,
    uintptr_t      ident,
    int16_t        filter,
    uint16_t       flags,
    uint32_t       fflags,
    intptr_t       data,
    void*          udata) {
    event->ident  = ident;
    event->filter = filter;
    event->flags  = flags;
    event->fflags = fflags;
    event->data   = data;
    event->udata  = udata;
}

#define EV_SET(e, i, f, a, b, d, u) MiniOSEventSet((e), (i), (f), (a), (b), (d), (u))

MINIOS_POSIX_BEGIN
/**
 * @brief Opens an empty event queue.
 */
int kqueue(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies changes once, then waits for up to capacity events.
 */
int kevent(
    int                    fd,
    const struct kevent*   changes,
    int                    count,
    struct kevent*         events,
    int                    capacity,
    const struct timespec* timeout) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
