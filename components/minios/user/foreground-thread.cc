/**
 * @file foreground-thread.cc
 * @brief POSIX lifecycle calls using the three-register foreground ABI.
 */

#include "user/include/pthread.h"

#include "abi/foreground-start.h"
#include "user/foreground-call.h"
#include "user/include/errno.h"
#include "user/thread-attributes.h"

namespace {

using XOS::MiniOS::Abi::ForegroundStart;
using XOS::MiniOS::Abi::Syscall;
using XOS::MiniOS::User::InvokeForeground;

/**
 * @brief Converts a normal callback return into a joinable exit value.
 * @param payload Private startup data on this thread's stack.
 */
[[noreturn]] void EnterThread(const ForegroundStart* payload) noexcept {
    const auto start = reinterpret_cast<void* (*)(void*)>(payload->callback_);
    pthread_exit(start(reinterpret_cast<void*>(payload->argument_)));
}

}  // namespace

/**
 * @brief Obtains the current scheduler identity without modifying errno.
 * @return Calling thread's process-local identifier.
 */
extern "C" pthread_t pthread_self() noexcept {
    return static_cast<pthread_t>(InvokeForeground(Syscall::GETTID, 0, 0, 0));
}

/**
 * @brief Publishes an initialized worker and its private startup arguments.
 * @param thread Receives the identifier only after successful allocation.
 * @param attributes Optional creation settings.
 * @param start User routine, called once by the new thread.
 * @param argument Opaque user pointer passed to the routine.
 * @return Zero or a positive error number without changing errno.
 */
extern "C" int pthread_create(
    pthread_t*            thread,
    const pthread_attr_t* attributes,
    void* (*start)(void*),
    void* argument) noexcept {
    using namespace XOS::MiniOS::User::ThreadAttributes;
    if (!thread || !start || (attributes && !HasThreadAttributes(attributes))) {
        return EINVAL;
    }

    const int flags = attributes ? *attributes : PTHREAD_CREATE_JOINABLE;
    if (flags & kAttrExplicit) {
        if (flags & kAttrRoundRobin) {
            return ENOTSUP;
        }
        if (flags & kAttrPriorityMask) {
            return EINVAL;
        }
    }

    const ForegroundStart payload{
        reinterpret_cast<uintptr_t>(start),
        reinterpret_cast<uintptr_t>(argument),
        static_cast<uintptr_t>(flags & kAttrDetached)};
    const auto result = InvokeForeground(
        Syscall::CREATE_FOREGROUND_THREAD,
        reinterpret_cast<uintptr_t>(thread),
        reinterpret_cast<uintptr_t>(EnterThread),
        reinterpret_cast<uintptr_t>(&payload));
    return result == -ENOMEM || result == -EBUSY ? EAGAIN : static_cast<int>(-result);
}

/**
 * @brief Waits for a joinable peer and releases its retained resources.
 * @param thread Thread to collect.
 * @param result Optional destination for the callback's pointer value.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_join(pthread_t thread, void** result) noexcept {
    return static_cast<int>(
        -InvokeForeground(Syscall::JOIN_THREAD, thread, reinterpret_cast<uintptr_t>(result), 0));
}

/**
 * @brief Releases the join right of a live or completed peer.
 * @param thread Target identifier in this process.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_detach(pthread_t thread) noexcept {
    return static_cast<int>(-InvokeForeground(Syscall::DETACH_THREAD, thread, 0, 0));
}

/**
 * @brief Terminates the caller and preserves its result until collection.
 * @param result Opaque return value for a future join.
 */
extern "C" [[noreturn]] void pthread_exit(void* result) noexcept {
    InvokeForeground(Syscall::EXIT_THREAD, reinterpret_cast<uintptr_t>(result), 0, 0);
    __builtin_unreachable();
}
