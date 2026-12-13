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
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/resource.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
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

namespace {

pthread_mutex_t g_mutex   = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t  g_changed = PTHREAD_COND_INITIALIZER;
unsigned        g_request;
unsigned        g_reply;
bool            g_stop;

/**
 * @brief Waits for a new request and returns its sequence under the mutex.
 * @param cookie Unused worker argument.
 * @return Null after the creator requests shutdown.
 */
void* Reply([[maybe_unused]] void* cookie) noexcept {
    if (pthread_mutex_lock(&g_mutex)) {
        _exit(138);
    }
    while (!g_stop) {
        while (!g_stop && g_reply == g_request) {
            if (pthread_cond_wait(&g_changed, &g_mutex)) {
                _exit(139);
            }
        }
        if (!g_stop) {
            g_reply = g_request;
            if (pthread_cond_signal(&g_changed)) {
                _exit(140);
            }
        }
    }
    if (pthread_mutex_unlock(&g_mutex)) {
        _exit(141);
    }
    return nullptr;
}

/**
 * @brief Times one complete request and reply with predicate rechecks.
 */
void Handoff() noexcept {
    if (pthread_mutex_lock(&g_mutex)) {
        _exit(142);
    }
    ++g_request;
    if (pthread_cond_signal(&g_changed)) {
        _exit(143);
    }
    while (g_reply != g_request) {
        if (pthread_cond_wait(&g_changed, &g_mutex)) {
            _exit(144);
        }
    }
    if (pthread_mutex_unlock(&g_mutex)) {
        _exit(145);
    }
}

/**
 * @brief Measures a monotonic read and an already due absolute sleep.
 */
void ExpiredSleep() noexcept {
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) || now.tv_nsec < 0 || now.tv_nsec >= 1000000000 ||
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &now, nullptr)) {
        _exit(149);
    }
}

}  // namespace

/**
 * @brief Excludes worker startup and shutdown from the measured handoffs.
 * @param measure Batch timing callback.
 */
extern "C" void MeasureSync(void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    pthread_t worker{};
    if (pthread_create(&worker, nullptr, Reply, nullptr)) {
        _exit(146);
    }
    Handoff();
    measure("condition-handoff", Handoff, 32, 32);
    if (pthread_mutex_lock(&g_mutex)) {
        _exit(147);
    }
    g_stop = true;
    if (pthread_cond_signal(&g_changed) || pthread_mutex_unlock(&g_mutex) ||
        pthread_join(worker, nullptr) || pthread_cond_destroy(&g_changed) ||
        pthread_mutex_destroy(&g_mutex)) {
        _exit(148);
    }
    measure("clock-expired", ExpiredSleep, 64, 64);
}

namespace {

unsigned g_order;
unsigned g_arrivals;

/**
 * @brief Records a preparation or completion step in the calling process.
 * @tparam Digit Identifier for this handler.
 */
template <unsigned Digit>
void RecordFork() noexcept {
    g_order = g_order * 10 + Digit;
}

/**
 * @brief Aligns two first stores to separate bytes on one protected page.
 * @param slot Address of the byte owned by this writer.
 * @return Original address after the store.
 */
void* StoreByte(void* slot) noexcept {
    __atomic_fetch_add(&g_arrivals, 1u, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_arrivals, __ATOMIC_ACQUIRE) != 2) {
        sched_yield();
    }
    *static_cast<volatile unsigned char*>(slot) = 73;
    return slot;
}

/**
 * @brief Tests registration order, parent write faults and private child data.
 */
void ForkStores() noexcept {
    g_order        = 0;
    g_arrivals     = 0;
    g_page[0]      = 42;
    g_page[64]     = 43;
    const auto pid = fork();
    if (!pid) {
        _exit(g_order == 2146 && g_page[0] == 42 && g_page[64] == 43 ? 0 : 1);
    }
    pthread_t writer{};
    if (pid < 0 || g_order != 2135 || pthread_create(&writer, nullptr, StoreByte, g_page)) {
        _exit(150);
    }
    StoreByte(g_page + 64);
    int   status = -1;
    void* token  = nullptr;
    if (pthread_join(writer, &token) || token != g_page || g_page[0] != 73 || g_page[64] != 73 ||
        waitpid(pid, &status, 0) != pid || status) {
        _exit(151);
    }
}

}  // namespace

/**
 * @brief Registers handlers outside the timed fork and recovery loop.
 * @param measure Batch timing callback.
 */
extern "C" void MeasureFork(void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    if (pthread_atfork(RecordFork<1>, RecordFork<3>, RecordFork<4>) ||
        pthread_atfork(RecordFork<2>, RecordFork<5>, RecordFork<6>)) {
        _exit(152);
    }
    measure("fork-cow-writers", ForkStores, 8, 8);
}

namespace {

/**
 * @brief Records exactly one invocation of the worker's cancellation handler.
 * @param argument Counter owned by the waiting creator.
 */
void CountCleanup(void* argument) noexcept {
    ++*static_cast<unsigned*>(argument);
}

/**
 * @brief Requests deferred cancellation and reaches an explicit cancellation point.
 * @param argument Cleanup counter borrowed until join.
 * @return Null only if cancellation was not acted upon.
 */
void* CancelSelf(void* argument) noexcept {
    pthread_cleanup_push(CountCleanup, argument);
    if (pthread_cancel(pthread_self())) {
        _exit(153);
    }
    pthread_testcancel();
    pthread_cleanup_pop(0);
    return nullptr;
}

/**
 * @brief Times creation through cleanup and collection, checking the exit sentinel.
 */
void CancelCycle() noexcept {
    unsigned  cleanups = 0;
    pthread_t worker{};
    void*     result = nullptr;
    if (pthread_create(&worker, nullptr, CancelSelf, &cleanups) || pthread_join(worker, &result) ||
        result != PTHREAD_CANCELED || cleanups != 1) {
        _exit(154);
    }
}

}  // namespace

/**
 * @brief Measures deferred self-cancellation using the same program on both kernels.
 * @param measure Batch timing callback.
 */
extern "C" void MeasureCancel(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    measure("cancel-cleanup", CancelCycle, 8, 8);
}

namespace {

/**
 * @brief Promotes the caller, checks the snapshot and restores ordinary scheduling.
 */
void PolicyCycle() noexcept {
    const auto        self = pthread_self();
    const sched_param ranked{1};
    const sched_param normal{};
    sched_param       observed{-1};
    int               policy = -1;
    if (pthread_setschedparam(self, SCHED_RR, &ranked) ||
        pthread_getschedparam(self, &policy, &observed) || policy != SCHED_RR ||
        observed.sched_priority != 1 || pthread_setschedparam(self, SCHED_OTHER, &normal) ||
        pthread_getschedparam(self, &policy, &observed) || policy != SCHED_OTHER ||
        observed.sched_priority != 0) {
        _exit(155);
    }
}

}  // namespace

/**
 * @brief Times both policy transitions including verification of both priorities.
 * @param measure Batch timing callback.
 */
extern "C" void MeasurePolicy(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    measure("policy-roundtrip", PolicyCycle, 32, 32);
}

namespace {

/*
 * Both systems execute the same image. The native smoke image uses its own mount name.
 */
const char* g_executable;

/**
 * @brief Replaces a forked child and checks its startup validation status.
 */
void ForkExec() noexcept {
    char       name[]        = "reloaded";
    char       marker[]      = "exec-check";
    char       variable[]    = "TOKEN=validated";
    char*      arguments[]   = {name, marker, nullptr};
    char*      environment[] = {variable, nullptr};
    const auto child         = fork();
    if (!child) {
        execve(g_executable, arguments, environment);
        _exit(156);
    }
    int status = -1;
    if (child < 0 || waitpid(child, &status, 0) != child || status != (47 << 8)) {
        _exit(157);
    }
}

/**
 * @brief Matches a complete startup string without relying on initialized libc state.
 * @param actual Borrowed startup entry.
 * @param expected Expected null-terminated bytes.
 * @return True on an exact match.
 */
[[nodiscard]] bool Equals(const char* actual, const char* expected) noexcept {
    if (!actual) {
        return false;
    }
    while (*actual && *actual == *expected) {
        ++actual;
        ++expected;
    }
    return *actual == *expected;
}

}  // namespace

/**
 * @brief Exits a reloaded child before it can start another benchmark.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @param envp Environment vector supplied by the loader.
 */
extern "C" void CheckReplacement(int argc, char** argv, char** envp) noexcept {
    if (argc == 2 && argv && Equals(argv[1], "exec-check")) {
        _exit(
            Equals(argv[0], "reloaded") && !argv[2] && envp && Equals(envp[0], "TOKEN=validated") &&
                    !envp[1]
                ? 47
                : 158);
    }
}

/**
 * @brief Times process creation, program replacement and collection together.
 * @param measure Batch timing callback.
 * @param path Absolute path of the current executable in the test filesystem.
 */
extern "C" void MeasureExec(
    void (*measure)(const char*, void (*)(), unsigned, unsigned),
    const char* path) noexcept {
    g_executable = path;
    measure("fork-exec-wait", ForkExec, 4, 4);
}
