/**
 * @file foreground-thread.cc
 * @brief POSIX lifecycle calls using the three-register foreground ABI.
 */

#include "user/include/pthread.h"

#include "abi/foreground-start.h"
#include "abi/scheduler.h"
#include "abi/futex.h"
#include "abi/foreground-wait.h"
#include "user/thread-word.h"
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

/**
 * @brief Finds the per-thread cleanup chain in the cleared stack prefix.
 * @return Reference to the innermost active handler.
 */
MiniOSCleanup*& CleanupHead() noexcept {
    return *reinterpret_cast<MiniOSCleanup**>(
        reinterpret_cast<uintptr_t>(MiniOSErrno()) + XOS::MiniOS::Abi::kCleanupHeadOffset);
}

/**
 * @brief Completes cancellation on the target stack through normal cleanup and key release.
 */
[[noreturn]] void Cancelled() noexcept {
    pthread_exit(PTHREAD_CANCELED);
}

/**
 * @brief Exchanges one cancellation policy without altering output on error.
 * @param operation State or delivery type selector.
 * @param value New policy bit.
 * @param previous Optional destination for the previous policy.
 * @return Zero or a positive error number.
 */
int SetCancellation(unsigned operation, int value, int* previous) noexcept {
    const auto result = InvokeForeground(Syscall::THREAD_CANCEL, operation, value, 0);
    if (result < 0) {
        return static_cast<int>(-result);
    }
    if (previous) {
        *previous = static_cast<int>(result);
    }
    return 0;
}

}  // namespace

/**
 * @brief Requests cancellation in a peer's own user context.
 * @param thread Process-local target identifier.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cancel(pthread_t thread) noexcept {
    return static_cast<int>(-InvokeForeground(
        Syscall::THREAD_CANCEL, 0, thread, reinterpret_cast<uintptr_t>(Cancelled)));
}

/**
 * @brief Enables or defers delivery of outstanding cancellation requests.
 * @param state New cancelability state.
 * @param previous Optional destination for the previous state.
 * @return Zero or EINVAL.
 */
extern "C" int pthread_setcancelstate(int state, int* previous) noexcept {
    return SetCancellation(1, state, previous);
}

/**
 * @brief Selects asynchronous or deferred delivery.
 * @param type Requested type.
 * @param previous Optional destination for the previous type.
 * @return Zero or EINVAL.
 */
extern "C" int pthread_setcanceltype(int type, int* previous) noexcept {
    return SetCancellation(2, type, previous);
}

/**
 * @brief Avoids a kernel transition when the thread has no pending request.
 */
extern "C" void pthread_testcancel() noexcept {
    const auto address =
        reinterpret_cast<uintptr_t>(MiniOSErrno()) + XOS::MiniOS::Abi::kCancellationPendingOffset;
    if (__atomic_load_n(reinterpret_cast<const uint8_t*>(address), __ATOMIC_ACQUIRE)) {
        InvokeForeground(Syscall::THREAD_CANCEL, 3, 0, 0);
    }
}

/**
 * @brief Links a handler until the matching pop or thread termination.
 * @param handler Stack record owned by the caller.
 */
extern "C" void MiniOSPushCleanup(MiniOSCleanup* handler) noexcept {
    handler->previous = CleanupHead();
    CleanupHead()     = handler;
}

/**
 * @brief Unlinks the top handler before calling user code.
 * @param execute Nonzero to run the removed handler.
 */
extern "C" void MiniOSPopCleanup(int execute) noexcept {
    auto* handler = CleanupHead();
    CleanupHead() = handler->previous;
    if (execute) {
        handler->routine(handler->argument);
    }
}

namespace XOS::MiniOS::User {

/**
 * @brief Parks on an unchanged private word without consuming a runnable slot.
 * @param word Aligned address in this process.
 * @param expected Value observed before entering the kernel.
 * @param deadline Optional absolute deadline.
 * @param clock Validated clock selected by the caller.
 * @param shared Whether the address requires an interprocess key.
 * @param cancellable Whether the caller permits cancellation.
 * @return Zero on wake or a positive error number.
 */
int WaitThreadWord(
    const uint32_t* word,
    uint32_t        expected,
    const timespec* deadline,
    clockid_t       clock,
    bool            shared,
    bool            cancellable) noexcept {
    const unsigned flags =
        (shared ? 0u : Abi::kFutexPrivate) | (cancellable ? Abi::kForegroundCancellable : 0);
    if (deadline) {
        if (deadline->tv_sec < 0) {
            return ETIMEDOUT;
        }
        const Abi::ForegroundWait wait{deadline->tv_sec, deadline->tv_nsec, expected};
        const unsigned            operation =
            flags | Abi::kFutexWaitBitset | (clock == CLOCK_REALTIME ? Abi::kFutexRealtime : 0);
        return static_cast<int>(-InvokeForeground(
            Abi::Syscall::FUTEX,
            reinterpret_cast<uintptr_t>(word),
            operation,
            reinterpret_cast<uintptr_t>(&wait)));
    }
    return static_cast<int>(-InvokeForeground(
        Abi::Syscall::FUTEX, reinterpret_cast<uintptr_t>(word), flags | Abi::kFutexWait, expected));
}

/**
 * @brief Resumes eligible waiters on the caller's word.
 * @param word Wait key in this process.
 * @param count Maximum number of peers to resume.
 * @param shared True to select the shared backing identity.
 */
void WakeThreadWord(const uint32_t* word, unsigned count, bool shared) noexcept {
    InvokeForeground(
        Abi::Syscall::FUTEX,
        reinterpret_cast<uintptr_t>(word),
        (shared ? 0u : Abi::kFutexPrivate) | Abi::kFutexWake,
        count);
}

}  // namespace XOS::MiniOS::User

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

    const int flags   = attributes ? *attributes : PTHREAD_CREATE_JOINABLE;
    uintptr_t options = flags & kAttrDetached;
    if (flags & kAttrExplicit) {
        const int priority = (flags & kAttrPriorityMask) >> kAttrPriorityShift;
        if (!XOS::MiniOS::Abi::IsSchedulingPriority(ThreadAttributePolicy(flags), priority)) {
            return EINVAL;
        }
        options |= static_cast<uintptr_t>(priority + 1) << 1;
    }

    const ForegroundStart payload{
        reinterpret_cast<uintptr_t>(start), reinterpret_cast<uintptr_t>(argument), options};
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

extern "C" void MiniOSReleaseThreadKeys() noexcept __attribute__((weak));
#if MINIOS_MODULE_c_threads
/**
 * @brief Present only when a program uses compiler-provided thread-local variables.
 */
extern "C" void MiniOSReleaseStaticTls() noexcept __attribute__((weak));
#endif

/**
 * @brief Drops cached pages only when the program linked the native allocator.
 */
extern "C" void MiniOSCollectHeap() noexcept __attribute__((weak));

/**
 * @brief Terminates the caller and preserves its result until collection.
 * @param result Opaque return value for a future join.
 */
extern "C" [[noreturn]] void pthread_exit(void* result) noexcept {
    while (CleanupHead()) {
        MiniOSPopCleanup(1);
    }
    if (MiniOSReleaseThreadKeys) {
        MiniOSReleaseThreadKeys();
    }
#if MINIOS_MODULE_c_threads
    if (MiniOSReleaseStaticTls) {
        MiniOSReleaseStaticTls();
    }
#endif
    if (MiniOSCollectHeap) {
        MiniOSCollectHeap();
    }
    InvokeForeground(Syscall::EXIT_THREAD, reinterpret_cast<uintptr_t>(result), 0, 0);
    __builtin_unreachable();
}
