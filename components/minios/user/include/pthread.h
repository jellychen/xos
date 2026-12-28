/**
 * @file pthread.h
 * @brief POSIX thread lifecycle and synchronization within and across processes.
 */

#ifndef MINIOS_USER_PTHREAD_H
#define MINIOS_USER_PTHREAD_H

#include "user/include/features.h"
#include "user/include/limits.h"
#include "user/include/pthread-cond.h"
#include "user/include/pthread-group.h"
#include "user/include/pthread-mutex.h"
#include "user/include/sched.h"

#include "user/include/sys/types.h"

typedef int      pthread_attr_t;
typedef uint32_t pthread_once_t;
typedef uint64_t pthread_key_t;

#define PTHREAD_ONCE_INIT 0
#define PTHREAD_NULL ((pthread_t)0)

#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1
#define PTHREAD_INHERIT_SCHED 0
#define PTHREAD_EXPLICIT_SCHED 1

#define PTHREAD_CANCEL_ENABLE 0
#define PTHREAD_CANCEL_DISABLE 1
#define PTHREAD_CANCEL_DEFERRED 0
#define PTHREAD_CANCEL_ASYNCHRONOUS 1
#define PTHREAD_CANCELED ((void*)-1)

typedef struct MiniOSCleanup {
    /**
     * @brief Cleanup callback invoked on unwinding or explicit execution.
     */
    void (*routine)(void*);

    /**
     * @brief Opaque argument borrowed until removal.
     */
    void* argument;

    /**
     * @brief Earlier handler restored when this entry is popped.
     */
    struct MiniOSCleanup* previous;
} MiniOSCleanup;

MINIOS_POSIX_BEGIN

/**
 * @brief Register callbacks in the calling process. Any callback may be null.
 */
int pthread_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void))
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initialize once, retrying when the initializer exits before completion.
 */
int   pthread_once(pthread_once_t* control, void (*initialize)(void)) MINIOS_POSIX_NOEXCEPT;
int   pthread_key_create(pthread_key_t* key, void (*destroy)(void*)) MINIOS_POSIX_NOEXCEPT;
int   pthread_key_delete(pthread_key_t key) MINIOS_POSIX_NOEXCEPT;
int   pthread_setspecific(pthread_key_t key, const void* value) MINIOS_POSIX_NOEXCEPT;
void* pthread_getspecific(pthread_key_t key) MINIOS_POSIX_NOEXCEPT;

int  pthread_cancel(pthread_t thread) MINIOS_POSIX_NOEXCEPT;
int  pthread_setcancelstate(int state, int* old) MINIOS_POSIX_NOEXCEPT;
int  pthread_setcanceltype(int type, int* old) MINIOS_POSIX_NOEXCEPT;
void pthread_testcancel(void) MINIOS_POSIX_NOEXCEPT;
void MiniOSPushCleanup(MiniOSCleanup* handler) MINIOS_POSIX_NOEXCEPT;
void MiniOSPopCleanup(int execute) MINIOS_POSIX_NOEXCEPT;

#define pthread_cleanup_push(fn, arg)                    \
    do {                                                 \
        MiniOSCleanup minios_cleanup = {(fn), (arg), 0}; \
        MiniOSPushCleanup(&minios_cleanup);
#define pthread_cleanup_pop(execute) \
    MiniOSPopCleanup(execute);       \
    }                                \
    while (0)

/**
 * @brief Returns the calling thread identity.
 */
pthread_t pthread_self(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares two native thread IDs.
 * @param first First thread ID.
 * @param second Second thread ID.
 * @return Nonzero when the IDs are equal.
 */
int pthread_equal(pthread_t first, pthread_t second) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the policy and priority of a thread in the current process.
 * @param thread Target thread.
 * @param policy Destination for the current scheduling policy.
 * @param parameters Destination for priority.
 * @return Zero or an error number returned directly.
 */
int pthread_getschedparam(pthread_t thread, int* policy, struct sched_param* parameters)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the policy and priority of a thread in the current process.
 * @param thread Target thread.
 * @param policy Requested scheduling policy.
 * @param parameters Priority in the requested policy.
 * @return Zero or an error number returned directly.
 */
int pthread_setschedparam(pthread_t thread, int policy, const struct sched_param* parameters)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes thread attributes for a joinable thread.
 * @param attributes Writable attributes.
 * @return Zero or a positive error number.
 */
int pthread_attr_init(pthread_attr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys a thread attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_attr_destroy(pthread_attr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a thread attribute object's detach state.
 * @param attributes Initialized attributes.
 * @param state Receives the joinable or detached state.
 * @return Zero or a positive error number.
 */
int pthread_attr_getdetachstate(const pthread_attr_t* attributes, int* state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Makes subsequently created threads joinable or detached.
 * @param attributes Initialized attributes.
 * @param state New detach state.
 * @return Zero or a positive error number.
 */
int pthread_attr_setdetachstate(pthread_attr_t* attributes, int state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads whether a new thread inherits or uses explicit scheduling attributes.
 * @param attributes Initialized thread attributes.
 * @param mode Receives the scheduling inheritance mode.
 * @return Zero or a positive error number.
 */
int pthread_attr_getinheritsched(const pthread_attr_t* attributes, int* mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects inheritance or explicit scheduling for newly created threads.
 * @param attributes Initialized thread attributes.
 * @param mode PTHREAD_INHERIT_SCHED or PTHREAD_EXPLICIT_SCHED.
 * @return Zero or a positive error number.
 */
int pthread_attr_setinheritsched(pthread_attr_t* attributes, int mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the policy stored for explicit scheduling.
 * @param attributes Initialized thread attributes.
 * @param policy Receives the stored scheduling policy.
 * @return Zero or a positive error number.
 */
int pthread_attr_getschedpolicy(const pthread_attr_t* attributes, int* policy)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Stores the scheduling policy to use with PTHREAD_EXPLICIT_SCHED.
 * @param attributes Initialized thread attributes.
 * @param policy Requested scheduling policy.
 * @return Zero or a positive error number.
 */
int pthread_attr_setschedpolicy(pthread_attr_t* attributes, int policy) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the static priority stored for explicit scheduling.
 * @param attributes Initialized thread attributes.
 * @param parameters Receives the stored priority.
 * @return Zero or a positive error number.
 */
int pthread_attr_getschedparam(const pthread_attr_t* attributes, struct sched_param* parameters)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Stores a priority within the attribute object's scheduling policy.
 * @param attributes Initialized thread attributes.
 * @param parameters Requested priority.
 * @return Zero or a positive error number.
 */
int pthread_attr_setschedparam(pthread_attr_t* attributes, const struct sched_param* parameters)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a thread in the current address space.
 * @param thread Destination for the new thread ID.
 * @param attributes Null to use the default attributes.
 * @param start User thread entry function.
 * @param argument Opaque argument passed to start.
 * @return Zero or an error number returned directly.
 */
int pthread_create(
    pthread_t*            thread,
    const pthread_attr_t* attributes,
    void* (*start)(void*),
    void* argument) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for and collects a joinable thread.
 * @param thread Target in the current process.
 * @param result Optional destination for the return value.
 * @return Zero or an error number returned directly.
 */
int pthread_join(pthread_t thread, void** result) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Arranges for a thread's slot and stack to be reclaimed without joining.
 * @param thread Joinable thread in the current process.
 * @return Zero or a positive error number.
 */
int pthread_detach(pthread_t thread) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Ends the calling thread.
 * @param result Opaque return value collected by pthread_join.
 */
MINIOS_POSIX_NORETURN void pthread_exit(void* result) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes the default mutex attributes.
 * @param attributes Writable attribute object.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_init(pthread_mutexattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys a mutex attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_destroy(pthread_mutexattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the mutex type.
 * @param attributes Initialized attributes.
 * @param kind Receives the mutex type.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_gettype(const pthread_mutexattr_t* attributes, int* kind)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects normal, error-checking or recursive mutex behavior.
 * @param attributes Initialized attributes.
 * @param kind Mutex type to set.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_settype(pthread_mutexattr_t* attributes, int kind) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the process scope of a mutex.
 * @param attributes Initialized attributes.
 * @param scope Receives PTHREAD_PROCESS_PRIVATE or PTHREAD_PROCESS_SHARED.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_getpshared(const pthread_mutexattr_t* attributes, int* scope)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects the process scope of a mutex.
 * @param attributes Initialized attributes.
 * @param scope PTHREAD_PROCESS_PRIVATE or PTHREAD_PROCESS_SHARED.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_setpshared(pthread_mutexattr_t* attributes, int scope) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes a mutex with the requested process scope.
 * @param mutex Writable mutex storage.
 * @param attributes Optional initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_mutex_init(pthread_mutex_t* mutex, const pthread_mutexattr_t* attributes)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys an unlocked mutex with no waiters.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
int pthread_mutex_destroy(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Acquires a mutex, blocking if another thread owns it.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
int pthread_mutex_lock(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Attempts to acquire a mutex without waiting.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
int pthread_mutex_trylock(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Acquires a mutex before an absolute realtime deadline.
 * @param mutex Initialized mutex.
 * @param deadline Absolute CLOCK_REALTIME time.
 * @return Zero or a positive error number.
 */
int pthread_mutex_timedlock(pthread_mutex_t* mutex, const struct timespec* deadline)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Acquires a mutex before a deadline on the specified clock.
 * @param mutex Initialized mutex.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param deadline Absolute expiration time on that clock.
 * @return Zero or a positive error number.
 */
int pthread_mutex_clocklock(
    pthread_mutex_t*       mutex,
    clockid_t              clock,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases the calling thread's ownership.
 * @param mutex Mutex held by the caller.
 * @return Zero or a positive error number.
 */
int pthread_mutex_unlock(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes condition attributes with CLOCK_REALTIME.
 * @param attributes Writable attribute object.
 * @return Zero or a positive error number.
 */
int pthread_condattr_init(pthread_condattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys a condition attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_condattr_destroy(pthread_condattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the clock used for timed condition waits.
 * @param attributes Initialized attributes.
 * @param clock Receives the clock identifier.
 * @return Zero or a positive error number.
 */
int pthread_condattr_getclock(const pthread_condattr_t* attributes, clockid_t* clock)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects the clock for timed condition waits.
 * @param attributes Initialized attributes.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @return Zero or a positive error number.
 */
int pthread_condattr_setclock(pthread_condattr_t* attributes, clockid_t clock)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the process scope of a condition variable.
 * @param attributes Initialized attributes.
 * @param scope Receives PTHREAD_PROCESS_PRIVATE or PTHREAD_PROCESS_SHARED.
 * @return Zero or a positive error number.
 */
int pthread_condattr_getpshared(const pthread_condattr_t* attributes, int* scope)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects the process scope of a condition variable.
 * @param attributes Initialized attributes.
 * @param scope PTHREAD_PROCESS_PRIVATE or PTHREAD_PROCESS_SHARED.
 * @return Zero or a positive error number.
 */
int pthread_condattr_setpshared(pthread_condattr_t* attributes, int scope) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes a condition variable with the requested process scope.
 * @param condition Writable condition storage.
 * @param attributes Optional initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_cond_init(pthread_cond_t* condition, const pthread_condattr_t* attributes)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys a condition variable with no waiters.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
int pthread_cond_destroy(pthread_cond_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases the mutex, waits and reacquires the mutex.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @return Zero or a positive error number.
 */
int pthread_cond_wait(pthread_cond_t* condition, pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits until notification or the configured clock's deadline.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @param deadline Absolute expiration time.
 * @return Zero or a positive error number.
 */
int pthread_cond_timedwait(
    pthread_cond_t*        condition,
    pthread_mutex_t*       mutex,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits until notification or the specified clock's deadline.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param deadline Absolute expiration time on that clock.
 * @return Zero or a positive error number.
 */
int pthread_cond_clockwait(
    pthread_cond_t*        condition,
    pthread_mutex_t*       mutex,
    clockid_t              clock,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Notifies at least one waiter when present.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
int pthread_cond_signal(pthread_cond_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Notifies every current waiter.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
int pthread_cond_broadcast(pthread_cond_t* condition) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
