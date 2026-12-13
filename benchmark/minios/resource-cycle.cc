/**
 * @file resource-cycle.cc
 * @brief Common advisory file lock and priority syscall workloads.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/mman.h"
#include "user/include/unistd.h"
#else
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/resource.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

int g_file = -1;
alignas(4096) unsigned char g_page[4096]{};

/**
 * @brief Charges and releases a resident page without including page fault latency.
 */
void PinCycle() noexcept {
    if (mlock(g_page, sizeof(g_page)) || munlock(g_page, sizeof(g_page)) || g_page[0] != 42) {
        _exit(133);
    }
}

/**
 * @brief Acquires and releases one exclusive range on a private, open inode.
 */
void LockCycle() noexcept {
    struct flock range{};
    range.l_type = F_WRLCK;
    range.l_len  = 4096;
    if (fcntl(g_file, F_SETLK, &range)) {
        _exit(128);
    }

    range.l_type = F_UNLCK;
    if (fcntl(g_file, F_SETLK, &range)) {
        _exit(129);
    }
}

/**
 * @brief Exercises the normal scheduling policy without requiring elevated priority.
 */
void PriorityCycle() noexcept {
    if (setpriority(PRIO_PROCESS, 0, 0) || getpriority(PRIO_PROCESS, 0) != 0) {
        _exit(130);
    }
}

/**
 * @brief Checks that duplication shares status but keeps independent descriptor flags.
 */
void DuplicateCycle() noexcept {
    const int alias = fcntl(g_file, F_DUPFD_CLOEXEC, 8);
    if (alias < 8 || fcntl(alias, F_GETFD) != FD_CLOEXEC || fcntl(g_file, F_GETFD) ||
        fcntl(alias, F_SETFL, O_APPEND) || !(fcntl(g_file, F_GETFL) & O_APPEND) ||
        fcntl(g_file, F_SETFL, 0) || (fcntl(alias, F_GETFL) & O_APPEND) || close(alias)) {
        _exit(134);
    }
}

/*
 * Both gates live until process termination. A completion post permits the
 * next iteration but does not imply that the posting thread has returned.
 */
sem_t g_release;
sem_t g_complete;

/**
 * @brief Waits until the creator has detached this worker before acknowledging it.
 * @param cookie Expected gate address passed through the native callback ABI.
 * @return Null after handing completion back to the creator.
 */
void* DetachedWorker(void* cookie) noexcept {
    if (cookie != &g_release || sem_wait(&g_release) || sem_post(&g_complete)) {
        _exit(135);
    }
    return nullptr;
}

/**
 * @brief Measures creation, live detachment and one semaphore round trip.
 */
void DetachCycle() noexcept {
    pthread_t id{};
    if (pthread_create(&id, nullptr, DetachedWorker, &g_release) || pthread_detach(id) ||
        sem_post(&g_release) || sem_wait(&g_complete)) {
        _exit(136);
    }
}

}  // namespace

/**
 * @brief Initializes process-lifetime gates outside the measured batches.
 * @param measure Shared timing harness taking iterations and operations per batch.
 */
extern "C" void MeasureDetach(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    if (sem_init(&g_release, 0, 0) || sem_init(&g_complete, 0, 0)) {
        _exit(137);
    }
    DetachCycle();
    measure("thread-detach", DetachCycle, 8, 8);
}

/**
 * @brief Uses identical operations and excludes file creation from the timed loop.
 * @param measure Harness that times and reports one callback under the supplied label.
 */
extern "C" void MeasureResources(void (*measure)(const char*, void (*)())) noexcept {
    g_file = open("/lock-cycle", O_CREAT | O_EXCL | O_RDWR, 0600);
    if (g_file < 0 || unlink("/lock-cycle")) {
        _exit(131);
    }
    measure("lock-range-pair", LockCycle);

    measure("nice-set-query", PriorityCycle);
    g_page[0] = 42;
    measure("mlock-pair", PinCycle);
    measure("descriptor-alias", DuplicateCycle);
    if (close(g_file)) {
        _exit(132);
    }
}
