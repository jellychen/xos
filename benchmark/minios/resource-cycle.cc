/**
 * @file resource-cycle.cc
 * @brief Common advisory file lock and priority syscall workloads.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "gate-cycle.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/poll.h"
#include "user/include/sys/select.h"
#include "user/include/semaphore.h"
#include "user/include/signal.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/mman.h"
#include "user/include/string.h"
#include "user/include/sys/utsname.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <sys/select.h>
#include <semaphore.h>
#include <signal.h>
#include <stdint.h>
#include <sys/resource.h>
#include <sys/mman.h>
#include <string.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

namespace {

int g_file = -1;
alignas(4096) unsigned char g_page[4096]{};

/**
 * @brief Queries both identity interfaces and checks the two node names agree.
 */
void IdentityCycle() noexcept {
    struct utsname record;
    char           name[256];
    if (uname(&record) || gethostname(name, sizeof(name)) || !record.sysname[0] ||
        !record.release[0] || !record.version[0] || strcmp(record.machine, "aarch64") ||
        strcmp(name, record.nodename)) {
        _exit(201);
    }
}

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
 * @brief Checks relative and group priority queries without changing process priorities.
 */
void GroupPriorityCycle() noexcept {
    errno = 0;
    if (nice(0) != 0 || getpriority(PRIO_PGRP, 0) != 0 || errno) {
        _exit(198);
    }
}

/**
 * @brief Reduces the descriptor limit, verifies both fields and restores the original pair.
 */
void LimitCycle() noexcept {
    struct rlimit before{};
    struct rlimit after{};
    if (getrlimit(RLIMIT_NOFILE, &before) || before.rlim_cur <= 32) {
        _exit(199);
    }
    const struct rlimit low{32, before.rlim_max};
    if (setrlimit(RLIMIT_NOFILE, &low) || getrlimit(RLIMIT_NOFILE, &after) ||
        after.rlim_cur != low.rlim_cur || after.rlim_max != low.rlim_max ||
        setrlimit(RLIMIT_NOFILE, &before)) {
        _exit(199);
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
 * @brief Verifies set selection and a complete descriptor-limit update and restore cycle.
 * @param measure Shared static benchmark harness.
 */
extern "C" void MeasureResourceUpdates(void (*measure)(const char*, void (*)())) noexcept {
    /*
     * Init may share group zero with unrelated system tasks. Measure the
     * same single-member process group in both boots and check its identity.
     */
    if ((getpgrp() != getpid() && setpgid(0, 0)) || getpgrp() != getpid()) {
        _exit(200);
    }
    measure("nice-group-query", GroupPriorityCycle);
    measure("limit-read-write", LimitCycle);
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
 * @brief Checks three distinct pages of the new stack after replacing the old image.
 * @return True if stores at equal offsets never alias one another.
 */
[[gnu::noinline]] bool CheckStackPages() noexcept {
    constexpr unsigned     page = 4096;
    volatile unsigned char bytes[2 * page + 1];
    for (unsigned i = 0; i < 3; ++i) {
        bytes[i * page] = static_cast<unsigned char>(i + 1);
    }
    asm volatile("" : : "r"(bytes) : "memory");
    return bytes[0] == 1 && bytes[page] == 2 && bytes[2 * page] == 3;
}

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
 * @brief Shared request and response published under a process-shared mutex.
 */
struct SharedExchange {
    /**
     * @brief Protects the payload and condition predicate.
     */
    pthread_mutex_t mutex_;

    /**
     * @brief Wakes the parent after the child publishes its reply.
     */
    pthread_cond_t changed_;

    /**
     * @brief Request value replaced by the child's computed result.
     */
    unsigned value_;
};

/*
 * The mapping stays live between timed batches. Every operation restores
 * the original unlocked state before handing it back to the next iteration.
 */
unsigned char* g_syncPage = nullptr;

/**
 * @brief Checks a conflicting invalidation followed by a successful asynchronous request.
 */
void SynchronizeLockedPage() noexcept {
    constexpr int flags = MS_INVALIDATE | MS_ASYNC;
    if (mlock(g_syncPage, 4096) || msync(g_syncPage, 4096, flags) != -1 || errno != EBUSY ||
        munlock(g_syncPage, 4096) || msync(g_syncPage, 4096, flags) || g_syncPage[0] != 87) {
        _exit(178);
    }
}

/**
 * @brief Shrinks a file and reuses shared and private virtual addresses after regrowth.
 * @param childResize True to resize from a child while its parent retains both aliases.
 */
void ResizeMappedFile(bool childResize) noexcept {
    constexpr size_t page   = 4096;
    constexpr int    access = PROT_READ | PROT_WRITE;
    auto*            shared =
        static_cast<unsigned char*>(mmap(nullptr, page, access, MAP_SHARED, g_file, page));
    auto* copy =
        static_cast<unsigned char*>(mmap(nullptr, page, access, MAP_PRIVATE, g_file, page));
    if (shared == MAP_FAILED || copy == MAP_FAILED) {
        _exit(171);
    }
    shared[0]         = 17;
    copy[0]           = 23;
    const pid_t child = childResize ? fork() : 0;
    if (!child) {
        if (shared[0] != 17 || copy[0] != 23 || ftruncate(g_file, page) ||
            ftruncate(g_file, 2 * page)) {
            _exit(172);
        }
        if (childResize) {
            _exit(0);
        }
    } else {
        int status = 0;
        if (child < 0 || waitpid(child, &status, 0) != child || status != 0) {
            _exit(173);
        }
    }

    if (shared[0] || copy[0]) {
        _exit(174);
    }
    copy[0]            = 31;
    shared[0]          = 42;
    unsigned char byte = 0;
    if (copy[0] != 31 || pread(g_file, &byte, 1, page) != 1 || byte != 42 || munmap(copy, page) ||
        munmap(shared, page)) {
        _exit(175);
    }
}

/**
 * @brief Times anonymous sharing, blocking handoff, child collection and final unmap.
 */
void SharedPageFork() noexcept {
    constexpr size_t length = 4096;
    auto*            page   = static_cast<SharedExchange*>(
        mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    pthread_mutexattr_t mutex{};
    pthread_condattr_t  condition{};
    if (page == MAP_FAILED || page->value_ || pthread_mutexattr_init(&mutex) ||
        pthread_mutexattr_setpshared(&mutex, PTHREAD_PROCESS_SHARED) ||
        pthread_mutex_init(&page->mutex_, &mutex) || pthread_mutexattr_destroy(&mutex) ||
        pthread_condattr_init(&condition) ||
        pthread_condattr_setpshared(&condition, PTHREAD_PROCESS_SHARED) ||
        pthread_cond_init(&page->changed_, &condition) || pthread_condattr_destroy(&condition) ||
        pthread_mutex_lock(&page->mutex_)) {
        _exit(159);
    }

    /*
     * The parent holds the mutex across fork. The child cannot publish its
     * reply until the parent has registered for the condition notification.
     */
    const pid_t child = fork();
    if (!child) {
        if (pthread_mutex_lock(&page->mutex_) || page->value_ != 21) {
            _exit(160);
        }
        page->value_ *= 2;
        if (pthread_cond_signal(&page->changed_) || pthread_mutex_unlock(&page->mutex_)) {
            _exit(161);
        }
        _exit(0);
    }
    if (child < 0) {
        _exit(162);
    }

    page->value_ = 21;
    while (page->value_ == 21) {
        if (pthread_cond_wait(&page->changed_, &page->mutex_)) {
            _exit(163);
        }
    }
    int status = -1;
    if (page->value_ != 42 || pthread_mutex_unlock(&page->mutex_) ||
        waitpid(child, &status, 0) != child || status || pthread_cond_destroy(&page->changed_) ||
        pthread_mutex_destroy(&page->mutex_) || munmap(page, length)) {
        _exit(164);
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
                    !envp[1] && CheckStackPages()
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

/**
 * @brief Runs the same process-shared exchange on both kernels.
 * @param measure Batch timing callback.
 */
extern "C" void MeasureShared(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    measure("shared-page-fork", SharedPageFork, 4, 4);
}

/**
 * @brief Uses a regular file on both kernels so the same executable exercises page revocation.
 * @param measure Batch timing callback.
 */
extern "C" void MeasureResize(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    g_file = open("/resize-cycle", O_CREAT | O_EXCL | O_RDWR, 0600);
    if (g_file < 0 || unlink("/resize-cycle") || ftruncate(g_file, 8192)) {
        _exit(176);
    }
    measure("truncate-refault", [] { ResizeMappedFile(false); }, 16, 16);
    measure("truncate-fork", [] { ResizeMappedFile(true); }, 4, 4);
    g_syncPage = static_cast<unsigned char*>(
        mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, g_file, 0));
    if (g_syncPage == MAP_FAILED) {
        _exit(179);
    }
    g_syncPage[0] = 87;
    measure("msync-lock-conflict", SynchronizeLockedPage, 32, 32);
    if (munmap(g_syncPage, 4096) || close(g_file)) {
        _exit(177);
    }
}

namespace {

sigset_t g_signals{};
pid_t    g_sender;

volatile sig_atomic_t g_observed;
uintptr_t             g_stackBase;

/**
 * @brief Confirms that the callback runs on the installed signal stack.
 * @param number Delivered signal.
 * @param info Origin and identity published by the kernel.
 * @param context Interrupted context.
 */
void Receive(int number, siginfo_t* info, void* context) noexcept {
    const auto address = reinterpret_cast<uintptr_t>(&number);
    g_observed         = number == SIGUSR1 && info && info->si_signo == number &&
                                 info->si_pid == g_sender && context && address >= g_stackBase &&
                                 address - g_stackBase < 16384
                             ? number
                             : -1;
}

/**
 * @brief Measures signal dispatch through a three-argument callback and complete return.
 */
void CatchSignal() noexcept {
    g_observed = 0;
    if (raise(SIGUSR1) || g_observed != SIGUSR1) {
        _exit(186);
    }
}

/**
 * @brief Measures temporary unblocking and verifies restoration after signal return.
 */
void SuspendSignal() noexcept {
    g_observed = 0;
    sigset_t mask{};
    if (raise(SIGUSR1) || g_observed || sigsuspend(&g_signals) != -1 || errno != EINTR ||
        g_observed != SIGUSR1 || pthread_sigmask(SIG_SETMASK, nullptr, &mask) ||
        sigismember(&mask, SIGUSR1) != 1) {
        _exit(187);
    }
}

/**
 * @brief Measures readback of the installed action without changing it.
 */
void QueryHandler() noexcept {
    struct sigaction action{};
    if (sigaction(SIGUSR1, nullptr, &action) || !(action.sa_flags & SA_ONSTACK) ||
        !(action.sa_flags & SA_SIGINFO) || action.sa_sigaction != Receive) {
        _exit(188);
    }
}

/**
 * @brief Installs a checked callback and restores both the disposition and stack after timing.
 * @param measure Batch timing callback.
 */
void MeasureHandlers(void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    auto* memory = mmap(nullptr, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    g_stackBase  = reinterpret_cast<uintptr_t>(memory);
    stack_t stack{};
    stack.ss_sp   = memory;
    stack.ss_size = 16384;
    stack_t          previous{};
    struct sigaction action{};
    struct sigaction original{};
    action.sa_sigaction = Receive;
    action.sa_flags     = SA_ONSTACK | SA_SIGINFO;
    if (memory == MAP_FAILED || sigaltstack(&stack, &previous) || sigemptyset(&action.sa_mask) ||
        sigaction(SIGUSR1, &action, &original)) {
        _exit(189);
    }
    measure("action-query", QueryHandler, 32, 32);
    measure("handler-alt-return", CatchSignal, 16, 16);
    sigset_t blocked{};
    if (sigemptyset(&blocked) || sigaddset(&blocked, SIGUSR1) ||
        pthread_sigmask(SIG_BLOCK, &blocked, &g_signals)) {
        _exit(190);
    }
    measure("suspend-restore", SuspendSignal, 16, 16);
    if (pthread_sigmask(SIG_SETMASK, &g_signals, nullptr) ||
        sigaction(SIGUSR1, &original, nullptr) || sigaltstack(&previous, nullptr) ||
        munmap(memory, 16384)) {
        _exit(191);
    }
}

/**
 * @brief Queues one real-time signal, inspects pending state and verifies its origin and payload.
 */
void SendAndWait() noexcept {
    siginfo_t          info{};
    sigset_t           pending{};
    const union sigval value{.sival_int = 593};
    if (sigqueue(g_sender, SIGRTMAX, value) || sigpending(&pending) ||
        sigismember(&pending, SIGRTMAX) != 1 || sigwaitinfo(&g_signals, &info) != SIGRTMAX ||
        info.si_code != SI_QUEUE || info.si_pid != g_sender || info.si_value.sival_int != 593) {
        _exit(180);
    }
}

/**
 * @brief Verifies both child transitions while a pipe keeps the resumed child alive.
 */
void StopAndContinue() noexcept {
    int ends[2];
    if (pipe(ends)) {
        _exit(183);
    }
    const auto child = fork();
    if (!child) {
        char reply = 0;
        if (close(ends[1]) || setpgid(0, 0) || getpgrp() != getpid() || raise(SIGSTOP) ||
            read(ends[0], &reply, 1) != 1 || reply != 'x') {
            _exit(184);
        }
        _exit(0);
    }
    int status = 0;
    if (child < 0 || close(ends[0]) || waitpid(child, &status, WUNTRACED) != child ||
        !WIFSTOPPED(status) || WSTOPSIG(status) != SIGSTOP || getpgid(child) != child ||
        kill(-child, SIGCONT) || waitpid(child, &status, WCONTINUED) != child ||
        !WIFCONTINUED(status) || write(ends[1], "x", 1) != 1 || close(ends[1]) ||
        waitpid(child, &status, 0) != child || status) {
        _exit(185);
    }
}

/**
 * @brief Checks that polling the drained queue returns immediately with the expected error.
 */
void PollEmpty() noexcept {
    constexpr timespec zero{};
    if (sigtimedwait(&g_signals, nullptr, &zero) != -1 || errno != EAGAIN) {
        _exit(181);
    }
}

}  // namespace

/**
 * @brief Blocks the same high signal outside both timed batches and restores the caller's mask.
 * @param measure Batch timing callback.
 */
extern "C" void MeasureSignals(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    sigset_t previous{};
    g_sender = getpid();
    if (sigemptyset(&g_signals) || sigaddset(&g_signals, SIGRTMAX) ||
        pthread_sigmask(SIG_BLOCK, &g_signals, &previous)) {
        _exit(179);
    }
    measure("signal-queue-wait", SendAndWait, 32, 32);
    measure("signal-poll-empty", PollEmpty, 64, 64);
    if (pthread_sigmask(SIG_SETMASK, &previous, nullptr)) {
        _exit(182);
    }
    measure("child-stop-continue", StopAndContinue, 4, 4);
    MeasureHandlers(measure);
}

namespace {

int      g_high;
int      g_output;
sigset_t g_waitMask{};

/**
 * @brief Checks one sparse readable descriptor near the top of the public set.
 */
void SparseSelect() noexcept {
    fd_set input{};
    FD_SET(g_high, &input);
    timeval snapshot{};
    if (select(g_high + 1, &input, nullptr, nullptr, &snapshot) != 1 || !FD_ISSET(g_high, &input)) {
        _exit(192);
    }
}

/**
 * @brief Verifies two independent ready bits and restoration of the caller's mask.
 */
void MaskedSelect() noexcept {
    fd_set input{};
    fd_set output{};
    FD_SET(g_high, &input);
    FD_SET(g_output, &output);
    const timespec snapshot{};
    if (pselect(g_high + 1, &input, &output, nullptr, &snapshot, &g_waitMask) != 2 ||
        !FD_ISSET(g_high, &input) || !FD_ISSET(g_output, &output)) {
        _exit(193);
    }
}

/**
 * @brief Measures masked polling with duplicate, ignored and writable entries.
 */
void MaskedPoll() noexcept {
    pollfd entries[] = {
        {  g_high,  POLLIN, 0},
        {      -1,  POLLIN, 5},
        {  g_high,  POLLIN, 0},
        {g_output, POLLOUT, 0}
    };
    const timespec snapshot{};
    if (ppoll(entries, 4, &snapshot, &g_waitMask) != 3 || entries[0].revents != POLLIN ||
        entries[1].revents || entries[2].revents != POLLIN || entries[3].revents != POLLOUT) {
        _exit(194);
    }
}

}  // namespace

/**
 * @brief Times readiness scans against separate pipes so capacity semantics agree.
 * @param measure Batch timing callback shared by both systems.
 */
extern "C" void MeasureReadiness(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    int      input[2];
    int      output[2];
    sigset_t previous{};
    if (pipe(input) || pipe(output) || write(input[1], "v", 1) != 1 ||
        pthread_sigmask(SIG_SETMASK, nullptr, &previous) || sigemptyset(&g_waitMask) ||
        sigaddset(&g_waitMask, SIGUSR2)) {
        _exit(195);
    }
    g_output = output[1];
    g_high   = fcntl(input[0], F_DUPFD, FD_SETSIZE - 1);
    if (g_high != FD_SETSIZE - 1) {
        _exit(196);
    }
    measure("select-sparse-1024", SparseSelect, 64, 64);
    measure("pselect-ready-mask", MaskedSelect, 64, 64);
    measure("ppoll-ready-mask", MaskedPoll, 64, 64);
    char     value = 0;
    sigset_t restored{};
    if (pthread_sigmask(SIG_SETMASK, nullptr, &restored) ||
        sigismember(&restored, SIGUSR2) != sigismember(&previous, SIGUSR2) ||
        read(g_high, &value, 1) != 1 || value != 'v' || close(g_high) || close(input[0]) ||
        close(input[1]) || close(output[0]) || close(output[1])) {
        _exit(197);
    }
}

#ifdef MINIOS_NATIVE_POSIX
/**
 * @brief Runs the native namespace workload outside the shared binary comparison.
 * @param measure Shared timing harness for checked batches.
 */
extern "C" void MeasureNamedSemaphore(
    void (*measure)(const char*, void (*)(), unsigned, unsigned)) noexcept {
    NamedSemaphoreCycle();
    measure("named-semaphore-cycle", NamedSemaphoreCycle, 32, 32);
}
#endif

/**
 * @brief Times the same identity queries on both systems.
 * @param measure Shared benchmark driver for one named operation.
 */
extern "C" void MeasureIdentity(void (*measure)(const char*, void (*)())) noexcept {
    measure("system-identity", IdentityCycle);
}
