/**
 * @file thread-life.cc
 * @brief Exercises native POSIX lifecycle calls on both user execution models.
 */

#if defined(MINIOS_FOREGROUND_USER)
#include "user/foreground-call.h"
#endif
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/unistd.h"

/**
 * @brief Runs the shared directory cursor and publication regression.
 * @param stream Fresh system directory borrowed for the duration of the test.
 * @return Zero on success or a failing stage number.
 */
extern "C" int CheckDirectoryThreads(DIR* stream) noexcept;

namespace {

/**
 * @brief Creator identity kept alive after the initial thread exits.
 */
pthread_t g_creator;

/**
 * @brief Each peer records its own identity before publishing its result by join.
 */
pthread_t g_seen[16];

/**
 * @brief Handshake for one detached worker at a time.
 */
unsigned g_phase;

/**
 * @brief Verifies startup, thread-local error state and both forms of exit.
 * @param argument Address of the peer's private output slot.
 * @return Original pointer on success, otherwise terminates the process.
 */
void* Record(void* argument) noexcept {
    auto* slot = static_cast<pthread_t*>(argument);
    if (errno || pthread_equal(pthread_self(), g_creator)) {
        _exit(11);
    }
    *slot            = pthread_self();
    const int marker = 40 + static_cast<int>(slot - g_seen);
    errno            = marker;
    if (sched_yield() || errno != marker || !pthread_equal(*slot, pthread_self())) {
        _exit(12);
    }
    if (marker & 1) {
        pthread_exit(slot);
    }
    return slot;
}

/**
 * @brief Creates peers before collecting them in reverse order.
 * @return Number of simultaneous joinable workers.
 */
unsigned Batch() noexcept {
    pthread_t ids[16]{};
    unsigned  count = 0;
    while (count < 16) {
        ids[count]      = ~0UL;
        const int error = pthread_create(&ids[count], nullptr, Record, &g_seen[count]);
        if (error == EAGAIN) {
            if (ids[count] != ~0UL) {
                _exit(13);
            }
            break;
        }
        if (error || pthread_equal(ids[count], g_creator)) {
            _exit(14);
        }
        ++count;
    }

    if (count < 3) {
        _exit(15);
    }
#if defined(MINIOS_FOREGROUND_USER)
    if (count == 16) {
        _exit(16);
    }
#endif
    for (unsigned i = count; i > 0; --i) {
        void*          result = nullptr;
        const unsigned slot   = i - 1;
        if (pthread_join(ids[slot], &result) || result != &g_seen[slot] ||
            ids[slot] != g_seen[slot] || errno != EBUSY) {
            _exit(17);
        }
    }
    return count;
}

/**
 * @brief Returns a value without dereferencing or narrowing it.
 * @param value Opaque pointer supplied by the parent thread.
 * @return The same pointer value.
 */
void* Echo(void* value) noexcept {
    return value;
}

/**
 * @brief Creates a descendant from a worker and checks the entire pointer width.
 * @param value Opaque bit pattern that must survive callback startup and join.
 * @return Descendant result.
 */
void* Nested(void* value) noexcept {
    pthread_t child{};
    void*     result = nullptr;
    if (pthread_create(&child, nullptr, Echo, value) || pthread_join(child, &result)) {
        _exit(27);
    }
    return result;
}

/**
 * @brief Exercises attribute round trips, policy validation and rollback on failed creation.
 */
void Scheduling() noexcept {
    pthread_attr_t attr;
    sched_param    parameters{};
    int            policy  = -1;
    int            inherit = -1;
    if (pthread_attr_init(&attr) || pthread_attr_getinheritsched(&attr, &inherit) ||
        inherit != PTHREAD_INHERIT_SCHED || pthread_attr_setinheritsched(&attr, 7) != EINVAL ||
        pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED) ||
        pthread_attr_getinheritsched(&attr, &inherit) || inherit != PTHREAD_EXPLICIT_SCHED ||
        pthread_attr_setschedpolicy(&attr, SCHED_RR) ||
        pthread_attr_getschedpolicy(&attr, &policy) || policy != SCHED_RR ||
        pthread_attr_setschedparam(&attr, &parameters) != EINVAL) {
        _exit(28);
    }
    parameters.sched_priority = 1;
    if (pthread_attr_setschedparam(&attr, &parameters)) {
        _exit(29);
    }
    parameters.sched_priority = 0;
    if (pthread_attr_getschedparam(&attr, &parameters) || parameters.sched_priority != 1) {
        _exit(30);
    }

    pthread_t id = ~0UL;
    if (pthread_attr_setschedpolicy(&attr, SCHED_OTHER) ||
        pthread_create(&id, &attr, Nested, nullptr) != EINVAL || id != ~0UL || errno != EBUSY) {
        _exit(31);
    }
    parameters.sched_priority = 0;
    void* value               = reinterpret_cast<void*>(UINTPTR_MAX - 17);
    void* result              = nullptr;
    if (pthread_attr_setschedpolicy(&attr, SCHED_OTHER) ||
        pthread_attr_setschedparam(&attr, &parameters) ||
        pthread_create(&id, &attr, Nested, value) || pthread_attr_destroy(&attr) ||
        pthread_join(id, &result) || result != value || errno != EBUSY) {
        _exit(32);
    }
}

/**
 * @brief Stays alive until the creator has completed detach checks.
 * @param argument Non-null requests self-detachment.
 * @return Null after the creator releases the worker.
 */
void* Detached(void* argument) noexcept {
    if (argument && pthread_detach(pthread_self())) {
        _exit(18);
    }
    __atomic_store_n(&g_phase, 1u, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != 2) {
        sched_yield();
    }
    __atomic_store_n(&g_phase, 3u, __ATOMIC_RELEASE);
    return nullptr;
}

/**
 * @brief Alternates creation-time, creator-side and self-detach paths beyond stack capacity.
 */
void DetachCycles() noexcept {
    pthread_attr_t attributes;
    int            state = -1;
    if (pthread_attr_init(&attributes) || pthread_attr_getdetachstate(&attributes, &state) ||
        state != PTHREAD_CREATE_JOINABLE || pthread_attr_setdetachstate(&attributes, 7) != EINVAL ||
        pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED) ||
        pthread_attr_getdetachstate(&attributes, &state) || state != PTHREAD_CREATE_DETACHED) {
        _exit(19);
    }

    for (unsigned round = 0; round < 18; ++round) {
        __atomic_store_n(&g_phase, 0u, __ATOMIC_RELEASE);
        pthread_t  id{};
        const auto method = round % 3;
        if (pthread_create(
                &id,
                method == 0 ? &attributes : nullptr,
                Detached,
                method == 2 ? &g_phase : nullptr)) {
            _exit(20);
        }
        while (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != 1) {
            sched_yield();
        }

        /*
         * Invalid joins and repeated detach are implementation diagnostics.
         * The worker stays alive until these checks finish.
         */
        if ((method == 1 && pthread_detach(id)) || pthread_join(id, nullptr) != EINVAL ||
            pthread_detach(id) != EINVAL || errno != EBUSY) {
            _exit(21);
        }
        __atomic_store_n(&g_phase, 2u, __ATOMIC_RELEASE);
        while (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != 3) {
            sched_yield();
        }
        sched_yield();
    }
    if (pthread_attr_destroy(&attributes)) {
        _exit(22);
    }
}

/**
 * @brief Collects the initial thread and proves the process survived its exit.
 * @param expected Opaque pointer supplied by the initial thread.
 * @return Never returns because the worker terminates the process with a marker.
 */
void* Finish(void* expected) noexcept {
    void* result = nullptr;
    if (pthread_join(g_creator, &result) || result != expected) {
        _exit(23);
    }
#if defined(MINIOS_FOREGROUND_USER)
    const auto online =
        XOS::MiniOS::User::InvokeForeground(XOS::MiniOS::Abi::Syscall::CPU_COUNT, 1, 0, 0);
    _exit(37 + static_cast<int>(online));
#else
    _exit(37);
#endif
}

}  // namespace

/**
 * @brief Uses a distinctive final status so premature process termination cannot pass.
 */
extern "C" [[noreturn]] void _start() noexcept {
    g_creator = pthread_self();
    errno     = EBUSY;
    if (pthread_join(g_creator, nullptr) != EDEADLK || errno != EBUSY) {
        _exit(24);
    }
    Scheduling();
    const unsigned capacity = Batch();
    DetachCycles();
    if (Batch() != capacity) {
        _exit(25);
    }

    DIR* stream = opendir("/bin");
    if (!stream) {
        _exit(33);
    }
    const int status = CheckDirectoryThreads(stream);
    if (closedir(stream) || status) {
        _exit(status ? status : 34);
    }

    pthread_t last{};
    if (pthread_create(&last, nullptr, Finish, &g_creator)) {
        _exit(26);
    }
    pthread_exit(&g_creator);
}
