/**
 * @file thread-shared.cc
 * @brief Exercises inherited shared pages, cross-process synchronization and page lifetime.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

constexpr size_t   kPage   = 4096;
constexpr int      kAccess = PROT_READ | PROT_WRITE;
constexpr int      kFlags  = MAP_SHARED | MAP_ANONYMOUS;
constexpr unsigned kRounds = 16;

/**
 * @brief Synchronization state on the first of two independently mapped pages.
 */
struct Channel {
    /**
     * @brief Protects the alternating request and reply numbers.
     */
    pthread_mutex_t mutex_;

    /**
     * @brief Signals a new request or reply using absolute monotonic deadlines.
     */
    pthread_cond_t changed_;

    /**
     * @brief Rendezvous before checking the inherited data page.
     */
    pthread_barrier_t barrier_;

    /**
     * @brief Keeps the child from reading the parent's partial update.
     */
    pthread_rwlock_t lock_;

    /**
     * @brief Confirms that the child has observed a conflicting write lock.
     */
    sem_t ready_;

    /**
     * @brief Releases the child after the parent has replaced its second page.
     */
    sem_t resume_;

    /**
     * @brief Even numbers belong to the parent, odd numbers to the child.
     */
    unsigned sequence_;
};

static_assert(sizeof(Channel) <= kPage);

/**
 * @brief Checks attribute independence, error handling and propagation into live objects.
 * @param channel Zeroed shared storage.
 */
void Initialize(Channel& channel) noexcept {
    pthread_mutexattr_t mutex{};
    pthread_condattr_t  condition{};
    int                 scope = -1;
    int                 kind  = -1;
    clockid_t           clock = -1;
    errno                     = EIO;
    if (pthread_mutexattr_init(&mutex) || pthread_mutexattr_getpshared(&mutex, &scope) ||
        scope != PTHREAD_PROCESS_PRIVATE ||
        pthread_mutexattr_setpshared(&mutex, PTHREAD_PROCESS_SHARED) ||
        pthread_mutexattr_settype(&mutex, PTHREAD_MUTEX_ERRORCHECK) ||
        pthread_mutexattr_setpshared(&mutex, -1) != EINVAL ||
        pthread_mutexattr_getpshared(&mutex, &scope) || scope != PTHREAD_PROCESS_SHARED ||
        pthread_mutexattr_gettype(&mutex, &kind) || kind != PTHREAD_MUTEX_ERRORCHECK ||
        pthread_mutex_init(&channel.mutex_, &mutex) ||
        pthread_mutexattr_setpshared(&mutex, PTHREAD_PROCESS_PRIVATE) ||
        pthread_mutexattr_gettype(&mutex, &kind) || kind != PTHREAD_MUTEX_ERRORCHECK ||
        pthread_mutexattr_destroy(&mutex) || errno != EIO) {
        _exit(61);
    }

    if (pthread_condattr_init(&condition) || pthread_condattr_getpshared(&condition, &scope) ||
        scope != PTHREAD_PROCESS_PRIVATE ||
        pthread_condattr_setclock(&condition, CLOCK_MONOTONIC) ||
        pthread_condattr_setpshared(&condition, PTHREAD_PROCESS_SHARED) ||
        pthread_condattr_setpshared(&condition, 2) != EINVAL ||
        pthread_condattr_getclock(&condition, &clock) || clock != CLOCK_MONOTONIC ||
        pthread_condattr_setclock(&condition, CLOCK_MONOTONIC) ||
        pthread_condattr_getpshared(&condition, &scope) || scope != PTHREAD_PROCESS_SHARED ||
        pthread_cond_init(&channel.changed_, &condition) ||
        pthread_condattr_setpshared(&condition, PTHREAD_PROCESS_PRIVATE) ||
        pthread_condattr_getclock(&condition, &clock) || clock != CLOCK_MONOTONIC ||
        pthread_condattr_destroy(&condition) || errno != EIO) {
        _exit(62);
    }

    pthread_barrierattr_t barrier{};
    pthread_rwlockattr_t  rwlock{};
    if (pthread_barrierattr_init(&barrier) ||
        pthread_barrierattr_setpshared(&barrier, PTHREAD_PROCESS_SHARED) ||
        pthread_barrier_init(&channel.barrier_, &barrier, 2) ||
        pthread_barrierattr_destroy(&barrier) || pthread_rwlockattr_init(&rwlock) ||
        pthread_rwlockattr_setpshared(&rwlock, PTHREAD_PROCESS_SHARED) ||
        pthread_rwlock_init(&channel.lock_, &rwlock) || pthread_rwlockattr_destroy(&rwlock) ||
        sem_init(&channel.ready_, 1, 0) || sem_init(&channel.resume_, 1, 0)) {
        _exit(63);
    }

    const timespec expired{};
    if (pthread_mutex_lock(&channel.mutex_) ||
        pthread_cond_timedwait(&channel.changed_, &channel.mutex_, &expired) != ETIMEDOUT ||
        pthread_mutex_lock(&channel.mutex_) != EDEADLK || pthread_mutex_unlock(&channel.mutex_)) {
        _exit(64);
    }
}

/**
 * @brief Exchanges notifications under the mutex, tolerating spurious wakeups.
 * @param channel Shared synchronization objects.
 * @param first First sequence number assigned to this process.
 */
void Exchange(Channel& channel, unsigned first) noexcept {
    const int arrival = pthread_barrier_wait(&channel.barrier_);
    if (arrival != 0 && arrival != PTHREAD_BARRIER_SERIAL_THREAD) {
        _exit(65);
    }

    timespec limit{};
    if (clock_gettime(CLOCK_MONOTONIC, &limit) || pthread_mutex_lock(&channel.mutex_)) {
        _exit(66);
    }

    limit.tv_sec += 3;
    for (unsigned next = first; next < 2 * kRounds; next += 2) {
        while (channel.sequence_ != next) {
            if (pthread_cond_timedwait(&channel.changed_, &channel.mutex_, &limit)) {
                _exit(67);
            }
        }
        ++channel.sequence_;
        if (first ? pthread_cond_broadcast(&channel.changed_)
                  : pthread_cond_signal(&channel.changed_)) {
            _exit(68);
        }
    }
    if (pthread_mutex_unlock(&channel.mutex_)) {
        _exit(69);
    }
}

/**
 * @brief Retains a mapping past removal of the parent's alias and then exits with it live.
 * @param channel Shared control page.
 * @param data Original second page.
 */
[[noreturn]] void Child(Channel& channel, unsigned char* data) noexcept {
    if (pthread_rwlock_tryrdlock(&channel.lock_) != EBUSY || sem_post(&channel.ready_) ||
        pthread_rwlock_rdlock(&channel.lock_) || *data != 73 ||
        pthread_rwlock_unlock(&channel.lock_)) {
        _exit(70);
    }

    *data = 99;
    Exchange(channel, 1);
    if (sem_wait(&channel.resume_) || *data != 99) {
        _exit(71);
    }
    *data = 127;
    _exit(0);
}

/**
 * @brief Verifies simultaneous access, independent protections and last-reference release.
 */
void Inherit() noexcept {
    auto* pages = static_cast<unsigned char*>(mmap(nullptr, kPage + 1, kAccess, kFlags, -1, 0));
    if (pages == MAP_FAILED || *pages || pages[kPage]) {
        _exit(72);
    }

    auto& channel = *reinterpret_cast<Channel*>(pages);
    auto* data    = pages + kPage;
    Initialize(channel);
    if (pthread_rwlock_wrlock(&channel.lock_)) {
        _exit(73);
    }

    const pid_t child = fork();
    if (!child) {
        Child(channel, data);
    }
    if (child < 0 || sem_wait(&channel.ready_)) {
        _exit(74);
    }

    *data = 73;
    if (mprotect(data, kPage, PROT_READ) || pthread_rwlock_unlock(&channel.lock_)) {
        _exit(75);
    }
    Exchange(channel, 0);
    if (*data != 99 || munmap(data, 1)) {
        _exit(76);
    }

    auto* replacement = static_cast<unsigned char*>(mmap(nullptr, kPage, kAccess, kFlags, -1, 0));
    if (replacement == MAP_FAILED || *replacement) {
        _exit(77);
    }

    *replacement = 42;
    int status   = -1;
    if (sem_post(&channel.resume_) || waitpid(child, &status, 0) != child || !WIFEXITED(status)) {
        _exit(78);
    }
    if (WEXITSTATUS(status)) {
        _exit(WEXITSTATUS(status));
    }
    if (*replacement != 42 || channel.sequence_ != 2 * kRounds ||
        pthread_mutex_destroy(&channel.mutex_) || pthread_cond_destroy(&channel.changed_) ||
        pthread_barrier_destroy(&channel.barrier_) || pthread_rwlock_destroy(&channel.lock_) ||
        sem_destroy(&channel.ready_) || sem_destroy(&channel.resume_) ||
        munmap(replacement, kPage) || munmap(pages, kPage)) {
        _exit(79);
    }
}

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Fills the foreground window twice and checks that all slots become reusable.
 */
void Exhaustion() noexcept {
    void*    pages[32]{};
    unsigned previous = 0;
    for (unsigned pass = 0; pass < 2; ++pass) {
        unsigned count = 0;
        while (count < 32) {
            void* page = mmap(nullptr, kPage, kAccess, kFlags, -1, 0);
            if (page == MAP_FAILED) {
                break;
            }
            pages[count++] = page;
        }
        if (count < 2 || count == 32 || errno != ENOMEM || (pass && previous != count)) {
            _exit(80);
        }
        previous = count;
        while (count) {
            if (munmap(pages[--count], kPage)) {
                _exit(81);
            }
        }
    }
}
#endif

}  // namespace

/**
 * @brief Reports success only after repeated fork, exit and mapping cleanup.
 */
extern "C" [[noreturn]] void _start() noexcept {
    if (mmap(nullptr, kPage, kAccess, kFlags | MAP_PRIVATE, -1, 0) != MAP_FAILED ||
        errno != EINVAL) {
        _exit(82);
    }
    for (unsigned pass = 0; pass < 3; ++pass) {
        Inherit();
    }
#if defined(MINIOS_FOREGROUND_USER)
    Exhaustion();
#endif
    _exit(49);
}
