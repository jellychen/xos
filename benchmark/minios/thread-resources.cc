/**
 * @file thread-resources.cc
 * @brief Process limits, group adjustments, inheritance and reclamation on each native ABI.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#if MINIOS_MODULE_mqueue
#include "user/include/mqueue.h"
#endif
#if MINIOS_MODULE_local_sockets
#include "user/include/sys/socket.h"
#endif

namespace {

static_assert(sizeof(rlimit) == 2 * sizeof(rlim_t));
static_assert(RLIM_SAVED_CUR == RLIM_INFINITY && RLIM_SAVED_MAX == RLIM_INFINITY);
static_assert(NZERO == 20);
static_assert(__is_same(decltype(&getpriority), int (*)(int, id_t) noexcept));
static_assert(__is_same(decltype(&setpriority), int (*)(int, id_t, int) noexcept));
static_assert(__is_same(decltype(&nice), int (*)(int) noexcept));

/**
 * @brief Exchanges a soft bound without changing the hard maximum.
 * @param resource Limit to exchange.
 * @param value Requested bound.
 * @return Previous pair for restoration.
 */
rlimit Lower(int resource, rlim_t value) noexcept {
    rlimit before{};
    if (getrlimit(resource, &before)) {
        _exit(101);
    }
    rlimit change{value, before.rlim_max};
    if (prlimit(0, resource, &change, &change) || change.rlim_cur != before.rlim_cur ||
        change.rlim_max != before.rlim_max) {
        _exit(102);
    }
    return change;
}

/**
 * @brief Verifies aliasing, invalid destinations and atomic error returns.
 */
void Exchange() noexcept {
    rlimit before{};
    if (getrlimit(RLIMIT_NLIMITS, &before) != -1 || errno != EINVAL ||
        getrlimit(RLIMIT_AS, nullptr) != -1 || errno != EFAULT ||
        setrlimit(RLIMIT_AS, nullptr) != -1 || errno != EFAULT ||
        prlimit(123456, RLIMIT_CPU, nullptr, &before) != -1 || errno != ESRCH) {
        _exit(103);
    }
    for (int i = 0; i < RLIMIT_NLIMITS; ++i) {
        rlimit       old{7, 11};
        const rlimit bad{2, 1};
        if (getrlimit(i, &before) || before.rlim_cur > before.rlim_max ||
            prlimit(0, i, &bad, &old) != -1 || errno != EINVAL || old.rlim_cur != 7 ||
            old.rlim_max != 11 || prlimit(getpid(), i, nullptr, &old) ||
            old.rlim_cur != before.rlim_cur || old.rlim_max != before.rlim_max) {
            _exit(104);
        }
    }
    const rlimit shortFiles{3, 3};
    if (getrlimit(RLIMIT_NOFILE, &before) ||
        prlimit(0, RLIMIT_NOFILE, &shortFiles, reinterpret_cast<rlimit*>(1)) != -1 ||
        errno != EFAULT || sysconf(_SC_OPEN_MAX) != static_cast<long>(before.rlim_cur) ||
        setrlimit(RLIMIT_NOFILE, reinterpret_cast<const rlimit*>(1)) != -1 || errno != EFAULT) {
        _exit(105);
    }
}

/**
 * @brief Exhausts one-slot and two-slot operations and keeps old high descriptors valid.
 */
void Descriptors() noexcept {
    const auto saved = Lower(RLIMIT_NOFILE, 2048);
    const int  high  = fcntl(1, F_DUPFD, 1025);
    if (high != 1025 || sysconf(_SC_OPEN_MAX) != 2048) {
        _exit(106);
    }
    int fds[2]{-13, -14};
    Lower(RLIMIT_NOFILE, 4);
    if (pipe(fds) != -1 || errno != EMFILE || fds[0] != -13 || fds[1] != -14 ||
        dup2(high, high) != high || dup2(high, 4) != -1 || errno != EBADF ||
        fcntl(1, F_DUPFD, 4) != -1 || errno != EINVAL) {
        _exit(107);
    }
#if MINIOS_MODULE_local_sockets
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != -1 || errno != EMFILE) {
        _exit(108);
    }
#endif
    const int last = dup(high);
    if (last != 3 || dup(1) != -1 || errno != EMFILE ||
        open("/limit-create", O_CREAT | O_EXCL | O_RDWR, 0600) != -1 || errno != EMFILE ||
        close(last) || close(high) || setrlimit(RLIMIT_NOFILE, &saved)) {
        _exit(109);
    }
    const int file = open("/limit-create", O_CREAT | O_EXCL | O_RDWR, 0600);
    if (file != 3 || close(file) || unlink("/limit-create") || pipe(fds) || fds[0] != 3 ||
        fds[1] != 4 || close(fds[0]) || close(fds[1])) {
        _exit(110);
    }
}

/**
 * @brief Checks partial writes, positioned writes, truncate, and default signal delivery.
 */
void FileSize() noexcept {
    const int  fd    = open("/bounded", O_RDWR | O_CREAT | O_TRUNC, 0600);
    const auto saved = Lower(RLIMIT_FSIZE, 3);
    char       bytes[4]{};
    if (fd < 0 || signal(SIGXFSZ, SIG_IGN) == SIG_ERR || write(fd, "abcd", 4) != 3 ||
        write(fd, "d", 1) != -1 || errno != EFBIG || pwrite(fd, "x", 1, 3) != -1 ||
        errno != EFBIG || ftruncate(fd, 4) != -1 || errno != EFBIG ||
        truncate("/bounded", 4) != -1 || errno != EFBIG || pread(fd, bytes, 4, 0) != 3 ||
        bytes[0] != 'a' || bytes[1] != 'b' || bytes[2] != 'c' ||
        signal(SIGXFSZ, SIG_DFL) == SIG_ERR) {
        _exit(111);
    }
    const auto child = fork();
    if (!child) {
        static_cast<void>(write(fd, "d", 1));
        _exit(112);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGXFSZ || setrlimit(RLIMIT_FSIZE, &saved) || write(fd, "d", 1) != 1 ||
        close(fd) || unlink("/bounded")) {
        _exit(113);
    }
}

/**
 * @brief Maps one private page to charge against both data and address space limits.
 * @return Allocated memory or the mapping failure sentinel.
 */
void* Page() noexcept {
    return mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
}

/**
 * @brief Tests rollback of denied reservations and duplicate page-lock accounting.
 */
void Memory() noexcept {
    const int bounds[]{RLIMIT_DATA, RLIMIT_AS};
    for (const int resource : bounds) {
        const auto saved = Lower(resource, 0);
        if (Page() != MAP_FAILED || errno != ENOMEM || setrlimit(resource, &saved)) {
            _exit(114);
        }
    }
    auto*      first = static_cast<char*>(Page());
    auto*      other = static_cast<char*>(Page());
    const auto saved = Lower(RLIMIT_MEMLOCK, 4096);
    if (first == MAP_FAILED || other == MAP_FAILED || mlock(first, 1) || mlock(first + 1, 1) ||
        mlock(other, 1) != -1 || errno != ENOMEM || munlock(first, 1) || mlock(other, 1) ||
        munmap(first, 4096) || munmap(other, 4096) || setrlimit(RLIMIT_MEMLOCK, &saved)) {
        _exit(115);
    }
}

/**
 * @brief Adds two process-wide steps from a worker.
 * @param token Round-trip join marker.
 * @return Unmodified token.
 */
void* Increment(void* token) noexcept {
    if (nice(1) < 0 || nice(1) < 0) {
        _exit(116);
    }
    return token;
}

/**
 * @brief Checks process and thread admission, followed by successful reuse.
 */
void Threads() noexcept {
    pthread_t ids[2]{};
    const int bounds[]{RLIMIT_NPROC, RLIMIT_STACK};
    for (const int bound : bounds) {
        const auto saved = Lower(bound, 1);
        if (pthread_create(ids, nullptr, Increment, nullptr) != EAGAIN ||
            (bound == RLIMIT_NPROC && (fork() != -1 || errno != EAGAIN)) ||
            setrlimit(bound, &saved)) {
            _exit(117);
        }
    }
    const auto        rt = Lower(RLIMIT_RTPRIO, 0);
    const sched_param p{5};
    if (sched_setscheduler(0, SCHED_RR, &p) != -1 || errno != EPERM ||
        setrlimit(RLIMIT_RTPRIO, &rt)) {
        _exit(118);
    }
    for (auto& id : ids) {
        if (pthread_create(&id, nullptr, Increment, &id)) {
            _exit(119);
        }
    }
    for (const auto& id : ids) {
        void* token = nullptr;
        if (pthread_join(id, &token) || token != &id) {
            _exit(120);
        }
    }
    if (getpriority(PRIO_PROCESS, 0) != 4 || setpriority(PRIO_PROCESS, 0, 0)) {
        _exit(121);
    }
}

/**
 * @brief Verifies signed priorities, saturation, permission errors and selector validation.
 */
void Priorities() noexcept {
    if (getpriority(99, 0) != -1 || errno != EINVAL || getpriority(PRIO_USER, 123) != -1 ||
        errno != ESRCH || setpriority(PRIO_PROCESS, 123456, 0) != -1 || errno != ESRCH ||
        nice(INT_MAX) != NZERO - 1 || nice(INT_MIN) != -NZERO ||
        setpriority(PRIO_PROCESS, getpid(), -1)) {
        _exit(122);
    }
    errno = 0;
    if (getpriority(PRIO_PROCESS, 0) != -1 || errno || nice(0) != -1 || errno ||
        setpriority(PRIO_USER, 0, 0) || getpriority(PRIO_USER, 0) != 0) {
        _exit(123);
    }
    const auto saved = Lower(RLIMIT_NICE, 0);
    if (nice(-1) != -1 || errno != EPERM || setpriority(PRIO_PROCESS, 0, -1) != -1 ||
        errno != EACCES || getpriority(PRIO_PROCESS, 0) != 0 || setrlimit(RLIMIT_NICE, &saved)) {
        _exit(125);
    }
}

/**
 * @brief Checks a remote change while a child is blocked and an all-or-none group denial.
 */
void Children() noexcept {
    int fds[2]{};
    if (pipe(fds) || setpriority(PRIO_PROCESS, 0, 3)) {
        _exit(126);
    }
    const auto parent = getpid();
    const auto child  = fork();
    if (!child) {
        char token = 0;
        if (close(fds[1]) || read(fds[0], &token, 1) != 1 || token != 'C' ||
            sysconf(_SC_OPEN_MAX) != 5 || dup(0) != 4 || dup(0) != -1 || errno != EMFILE ||
            getpriority(PRIO_PROCESS, parent) != 3 || getpriority(PRIO_PROCESS, 0) != 2 ||
            nice(-1) != -1 || errno != EPERM) {
            _exit(127);
        }
        rlimit restored{6, 6};
        if (setrlimit(RLIMIT_NOFILE, &restored) != -1 || errno != EPERM) {
            _exit(128);
        }
        _exit(0);
    }
    const rlimit bound{5, 5};
    const rlimit none{0, 0};
    rlimit       before{};
    if (child < 0 || getpriority(PRIO_PROCESS, child) != 3 || setpriority(PRIO_PROCESS, child, 2) ||
        getpriority(PRIO_PGRP, getpgrp()) != 2 || prlimit(child, RLIMIT_NICE, &none, nullptr) ||
        prlimit(child, RLIMIT_NOFILE, &bound, &before) || before.rlim_cur != 1024 ||
        sysconf(_SC_OPEN_MAX) != 1024 || setpriority(PRIO_PGRP, 0, 1) != -1 || errno != EACCES ||
        getpriority(PRIO_PROCESS, 0) != 3 || getpriority(PRIO_PROCESS, child) != 2 ||
        close(fds[0]) || write(fds[1], "C", 1) != 1 || close(fds[1])) {
        _exit(129);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child || status ||
        prlimit(child, RLIMIT_NOFILE, nullptr, &before) != -1 || errno != ESRCH ||
        setpriority(PRIO_PROCESS, 0, 0)) {
        _exit(130);
    }
}

/**
 * @brief Checks that a realtime occurrence is released after synchronous consumption.
 */
void Queues() noexcept {
    const auto saved = Lower(RLIMIT_SIGPENDING, 1);
    sigset_t   mask{}, original{};
    sigval     value{};
    int        signalNumber = 0;
    if (sigemptyset(&mask) || sigaddset(&mask, SIGRTMIN) ||
        sigprocmask(SIG_BLOCK, &mask, &original) || sigqueue(getpid(), SIGRTMIN, value) ||
        sigqueue(getpid(), SIGRTMIN, value) != -1 || errno != EAGAIN ||
        sigwait(&mask, &signalNumber) || signalNumber != SIGRTMIN ||
        sigprocmask(SIG_SETMASK, &original, nullptr) || setrlimit(RLIMIT_SIGPENDING, &saved)) {
        _exit(131);
    }
#if MINIOS_MODULE_mqueue
    const auto queues = Lower(RLIMIT_MSGQUEUE, 1);
    mq_attr    attr{0, 1, 1, 0};
    const int  first = mq_open("/rl-held", O_CREAT | O_EXCL | O_RDWR, 0600u, &attr);
    if (first < 0 || mq_unlink("/rl-held") ||
        mq_open("/rl-held", O_CREAT | O_EXCL | O_RDWR, 0600u, &attr) != -1 || errno != EMFILE ||
        mq_close(first)) {
        _exit(132);
    }
    const int second = mq_open("/rl-held", O_CREAT | O_EXCL | O_RDWR, 0600u, &attr);
    if (second < 0 || mq_unlink("/rl-held") || mq_close(second) ||
        setrlimit(RLIMIT_MSGQUEUE, &queues)) {
        _exit(133);
    }
#endif
}

/**
 * @brief Checks rollback on an insufficient stack, then replaces the running image.
 */
[[noreturn]] void Replace() noexcept {
#if defined(__aarch64__) && !MINIOS_MODULE_shell
    constexpr char path[] = "/bin/sh";
#else
    constexpr char path[] = "/bin/resources";
#endif
    const auto stack = Lower(RLIMIT_STACK, 1);
    if (execl(path, "resources", "reload", static_cast<char*>(nullptr)) != -1 || errno != ENOMEM ||
        setrlimit(RLIMIT_STACK, &stack)) {
        _exit(139);
    }
    const rlimit files{37, 39};
    if (setrlimit(RLIMIT_NOFILE, &files) || setpriority(PRIO_PROCESS, 0, 6)) {
        _exit(140);
    }
    execl(path, "resources", "reload", static_cast<char*>(nullptr));
    _exit(141);
}

/**
 * @brief Measures a priority lookup and complete limit exchange with readback.
 */
void Measure() noexcept {
    timespec start{}, stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(134);
    }
    for (unsigned i = 0; i < 32; ++i) {
        rlimit       saved{};
        const rlimit low{32, 1048576};
        if (getpriority(PRIO_PGRP, 0) != 0 || prlimit(0, RLIMIT_NOFILE, &low, &saved) ||
            saved.rlim_cur != 1024 || sysconf(_SC_OPEN_MAX) != 32 ||
            setrlimit(RLIMIT_NOFILE, &saved)) {
            _exit(135);
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(136);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 32 || elapsed > UINT32_MAX) {
        _exit(137);
    }
    const auto average = static_cast<unsigned>(elapsed) / 32;
    char       text[]  = "resources 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[10 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(138);
    }
}

}  // namespace

/**
 * @brief Reports success only after a fresh executable observes both inherited bounds.
 * @param argc Argument count supplied by the native loader.
 * @param argv Argument vector containing the reload marker after exec.
 */
extern "C" [[noreturn]] void _start(int argc, char** argv) noexcept {
    if (argc == 2 && argv[1][0] == 'r') {
        rlimit files{};
        if (getrlimit(RLIMIT_NOFILE, &files) || files.rlim_cur != 37 || files.rlim_max != 39 ||
            getpriority(PRIO_PROCESS, 0) != 6) {
            _exit(142);
        }
        _exit(71);
    }
    Exchange();
    Descriptors();
    FileSize();
    Memory();
    Queues();
    Priorities();
    Children();
    Threads();
    Measure();
    Replace();
}
