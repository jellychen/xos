/**
 * @file mqueue.cc
 * @brief Descriptor-based message queues shared by all native ABIs.
 */

#include "user/include/mqueue.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "user/foreground-call.h"
#else
#include "arch/arm64/user-call.h"
#endif

#include <stdarg.h>

namespace {

using XOS::MiniOS::Abi::Syscall;

/**
 * @brief Marshals queue operations into a single ABI across all ports.
 * @param call Native message service.
 * @param first Name or descriptor number.
 * @param second Descriptor flags, payload or attribute pointer.
 * @param third Queue attributes, previous attributes or buffer size.
 * @param fourth Creation mode, priority or priority destination.
 * @param fifth Optional absolute realtime deadline.
 * @return Nonnegative result or minus one with errno set.
 */
intptr_t Request(
    Syscall   call,
    uintptr_t first,
    uintptr_t second = 0,
    uintptr_t third  = 0,
    uintptr_t fourth = 0,
    uintptr_t fifth  = 0) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    /*
     * Keep the snapshot live until the scheduler finishes any blocked call.
     */
    const uintptr_t arguments[] = {first, second, third, fourth, fifth};
    const auto      result =
        XOS::MiniOS::User::InvokeForeground(call, reinterpret_cast<uintptr_t>(arguments), 0, 0);
#else
    const auto result = XOS::MiniOS::User::Invoke(call, first, second, third, fourth, fifth);
#endif
    if (result < 0) {
        errno = static_cast<int>(-result);
        return -1;
    }
    return result;
}

/**
 * @brief Encodes an optional user pointer for validation by the kernel.
 * @param pointer Address in the caller's address space.
 * @return Native register bits.
 */
uintptr_t Address(const void* pointer) noexcept {
    return reinterpret_cast<uintptr_t>(pointer);
}

}  // namespace

/**
 * @brief Opens a named priority queue, optionally creating it atomically.
 * @param name Slash-prefixed single-component queue name.
 * @param flags Access and creation flags, followed by mode_t and an attribute pointer for O_CREAT.
 * @return New descriptor or minus one with errno set.
 */
extern "C" mqd_t mq_open(const char* name, int flags, ...) noexcept {
    mode_t         mode = 0;
    const mq_attr* attr = nullptr;
    if (flags & O_CREAT) {
        va_list options;
        va_start(options, flags);
        mode = va_arg(options, mode_t);
        attr = va_arg(options, const mq_attr*);
        va_end(options);
    }
    return Request(Syscall::MQ_OPEN, Address(name), flags, Address(attr), mode);
}

/**
 * @brief Releases the descriptor and any notification attached through it.
 * @param queue Open queue descriptor.
 * @return Zero or minus one with errno set.
 */
extern "C" int mq_close(mqd_t queue) noexcept {
    return Request(Syscall::MQ_CLOSE, queue);
}

/**
 * @brief Removes the name while preserving already open descriptions.
 * @param name Slash-prefixed single-component queue name.
 * @return Zero or minus one with errno set.
 */
extern "C" int mq_unlink(const char* name) noexcept {
    return Request(Syscall::MQ_UNLINK, Address(name));
}

/**
 * @brief Registers one empty-to-nonempty notification for the calling process.
 * @param queue Open queue descriptor.
 * @param event Signal or silent request, or null to withdraw.
 * @return Zero or minus one with errno set.
 */
extern "C" int mq_notify(mqd_t queue, const sigevent* event) noexcept {
    return Request(Syscall::MQ_NOTIFY, queue, Address(event));
}

/**
 * @brief Reads queue and description attributes atomically.
 * @param queue Open queue descriptor.
 * @param attr Receives the current flags, limits and occupancy.
 * @return Zero or minus one with errno set.
 */
extern "C" int mq_getattr(mqd_t queue, mq_attr* attr) noexcept {
    if (!attr) {
        errno = EFAULT;
        return -1;
    }
    return Request(Syscall::MQ_ATTR, queue, 0, Address(attr));
}

/**
 * @brief Changes O_NONBLOCK on the shared open description.
 * @param queue Open queue descriptor.
 * @param attr Replacement blocking flags.
 * @param old Optional destination for all prior attributes.
 * @return Zero or minus one with errno set.
 */
extern "C" int mq_setattr(mqd_t queue, const mq_attr* attr, mq_attr* old) noexcept {
    if (!attr) {
        errno = EFAULT;
        return -1;
    }
    return Request(Syscall::MQ_ATTR, queue, Address(attr), Address(old));
}

/**
 * @brief Inserts a record after earlier records of equal priority.
 * @param queue Open queue descriptor.
 * @param data Message bytes.
 * @param size Payload length in bytes.
 * @param priority Priority below MQ_PRIO_MAX.
 * @return Zero or minus one with errno set.
 */
extern "C" int mq_send(mqd_t queue, const char* data, size_t size, unsigned priority) noexcept {
    return Request(Syscall::MQ_SEND, queue, Address(data), size, priority);
}

/**
 * @brief Removes the oldest highest-priority record.
 * @param queue Open queue descriptor.
 * @param data Destination for a complete record.
 * @param size Buffer capacity, at least mq_msgsize bytes.
 * @param priority Optional priority destination.
 * @return Received byte count or minus one with errno set.
 */
extern "C" ssize_t mq_receive(mqd_t queue, char* data, size_t size, unsigned* priority) noexcept {
    return Request(Syscall::MQ_RECEIVE, queue, Address(data), size, Address(priority));
}

/**
 * @brief Inserts a record after earlier records of equal priority with a bounded wait.
 * @param queue Open queue descriptor.
 * @param data Message bytes.
 * @param size Payload length in bytes.
 * @param priority Priority below MQ_PRIO_MAX.
 * @param deadline Absolute CLOCK_REALTIME timeout when blocking.
 * @return Zero or minus one with errno set.
 */
extern "C" int mq_timedsend(
    mqd_t           queue,
    const char*     data,
    size_t          size,
    unsigned        priority,
    const timespec* deadline) noexcept {
    return Request(Syscall::MQ_SEND, queue, Address(data), size, priority, Address(deadline));
}

/**
 * @brief Removes the oldest highest-priority record with a bounded wait.
 * @param queue Open queue descriptor.
 * @param data Destination for a complete record.
 * @param size Buffer capacity, at least mq_msgsize bytes.
 * @param priority Optional priority destination.
 * @param deadline Absolute CLOCK_REALTIME timeout when blocking.
 * @return Received byte count or minus one with errno set.
 */
extern "C" ssize_t mq_timedreceive(
    mqd_t           queue,
    char*           data,
    size_t          size,
    unsigned*       priority,
    const timespec* deadline) noexcept {
    return Request(
        Syscall::MQ_RECEIVE, queue, Address(data), size, Address(priority), Address(deadline));
}
