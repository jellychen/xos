/**
 * @file named-semaphore.cc
 * @brief Named semaphore operations shared by all native ABIs.
 */

#include "user/include/semaphore.h"

#include "abi/semaphore.h"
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
 * @brief Normalizes a three-argument native semaphore request.
 * @param call Open, close or unlink operation.
 * @param address Name or live mapping in the calling process.
 * @param flags Optional open flags and creation permissions.
 * @param value Initial token count on creation.
 * @return Nonnegative syscall result or -1 after updating errno.
 */
intptr_t
Request(Syscall call, const void* address, unsigned flags = 0, unsigned value = 0) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    using XOS::MiniOS::User::InvokeForeground;
    const auto result = InvokeForeground(call, reinterpret_cast<uintptr_t>(address), flags, value);
#else
    using XOS::MiniOS::User::Invoke;
    const auto result = Invoke(call, reinterpret_cast<uintptr_t>(address), flags, value);
#endif
    if (result < 0) {
        errno = static_cast<int>(-result);
        return -1;
    }
    return result;
}

}  // namespace

/**
 * @brief Collects optional creation arguments before invoking the name lookup.
 * @param name Absolute single-component semaphore name.
 * @param flags O_CREAT requires a mode_t followed by an unsigned count.
 * @return Process-local handle or SEM_FAILED with errno set.
 */
extern "C" sem_t* sem_open(const char* name, int flags, ...) noexcept {
    using namespace XOS::MiniOS::Abi;
    unsigned initial = 0;
    unsigned options = flags;
    if (flags & O_CREAT) {
        va_list extra;
        va_start(extra, flags);
        const auto mode = va_arg(extra, mode_t);
        initial         = va_arg(extra, unsigned);
        va_end(extra);
        options |= kSemaphoreModePresent | ((mode & 0777u) << kSemaphoreModeShift);
    }
    const auto address = Request(Syscall::SEM_OPEN, name, options, initial);
    return address < 0 ? SEM_FAILED : reinterpret_cast<sem_t*>(address);
}

/**
 * @brief Releases one local open reference.
 * @param semaphore Handle previously returned by sem_open.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_close(sem_t* semaphore) noexcept {
    return static_cast<int>(Request(Syscall::SEM_CLOSE, semaphore));
}

/**
 * @brief Removes a name independently of any existing handles.
 * @param name Absolute single-component semaphore name.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_unlink(const char* name) noexcept {
    return static_cast<int>(Request(Syscall::SEM_UNLINK, name));
}
