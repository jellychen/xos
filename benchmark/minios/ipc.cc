/**
 * @file ipc.cc
 * @brief Native environment ownership, shared memory lifetime and queue deadlines.
 */

#include "descriptor-parity.h"
#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/mqueue.h"
#include "user/include/stdlib.h"
#include "user/include/signal.h"
#include "user/include/sys/io_uring.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/program-io.h"

namespace {

using XOS::MiniOS::Detail::MatchesText;
using namespace XOS::MiniOS::User;

void Check(bool ok, unsigned line = __builtin_LINE()) noexcept {
    if (!ok) {
        static_cast<void>(Print(2, "ipc failure "));
        static_cast<void>(PrintCount(2, line));
        static_cast<void>(Print(2, "\n"));
        _exit(1);
    }
}

void Collect(pid_t child) noexcept {
    int status = -1;
    Check(child > 0 && waitpid(child, &status, 0) == child && status == 0);
}

uint64_t Now(clockid_t type = CLOCK_MONOTONIC) noexcept {
    timespec value{};
    Check(!clock_gettime(type, &value));
    return value.tv_sec * 1000000000ull + value.tv_nsec;
}

timespec Deadline(unsigned ms) noexcept {
    const auto value = Now(CLOCK_REALTIME) + ms * 1000000ull;
    return {static_cast<long>(value / 1000000000), static_cast<long>(value % 1000000000)};
}

void Measure(auto operation) noexcept {
    for (int i = 0; i < 5; ++i) {
        const auto start = Now();
        operation();
        const auto elapsed = Now() - start;
        Check(elapsed > 0 && elapsed < UINT32_MAX && PrintCount(1, elapsed) && Print(1, "\n"));
    }
}

/**
 * @brief Temporarily lowers a soft limit, preserving its inherited hard ceiling.
 * @param resource Limit selector.
 * @param bytes Requested soft bound in the units of the resource.
 * @return Original limit for restoration.
 */
rlimit Limit(int resource, rlim_t bytes) noexcept {
    rlimit previous{};
    Check(!getrlimit(resource, &previous));
    const rlimit value{bytes, previous.rlim_max};
    Check(!setrlimit(resource, &value));
    return previous;
}

/**
 * @brief Tests refusal of new residency and retention of existing mappings.
 */
void Resident() noexcept {
    constexpr int kFlags = MAP_PRIVATE | MAP_ANONYMOUS;
    auto* page = static_cast<char*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE, kFlags, -1, 0));
    Check(page != MAP_FAILED);
    page[0] = 42;

    const auto saved = Limit(RLIMIT_RSS, 0);
    Check(mmap(nullptr, 4096, PROT_READ, kFlags, -1, 0) == MAP_FAILED && errno == ENOMEM);
    Check(page[0] == 42 && !setrlimit(RLIMIT_RSS, &saved));
    Check(!munmap(page, 4096));
}

/**
 * @brief Exhausts a process-wide pin budget and checks partial registration rollback.
 */
void Pin() noexcept {
    io_uring_params params{};
    const int       first = io_uring_setup(2, &params);
    params                = {};
    const int second      = io_uring_setup(2, &params);
    Check(first >= 0 && second >= 0);
    auto* page = static_cast<char*>(
        mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Check(page != MAP_FAILED);
    iovec spans[] = {
        {       page, 1},
        {page + 4096, 1}
    };

    const auto saved = Limit(RLIMIT_MEMLOCK, 4096);
    Check(mlock(page + 4095, 2) == -1 && errno == ENOMEM);
    Check(!mlock(page, 4096) && !mlock(page + 1, 1));
    Check(io_uring_register(first, IORING_REGISTER_BUFFERS, spans + 1, 1) == -1 && errno == ENOMEM);
    Check(!mprotect(page, 4096, PROT_READ));
    Check(!mprotect(page, 4096, PROT_READ | PROT_WRITE));
    Check(!madvise(page, 4096, MADV_PAGEOUT));
    Check(mlock(page + 4096, 1) == -1 && errno == ENOMEM);
    Check(!munlock(page + 1, 1));
    Check(io_uring_register(first, IORING_REGISTER_BUFFERS, spans, 2) == -1 && errno == ENOMEM);
    Check(!io_uring_register(first, IORING_REGISTER_BUFFERS, spans, 1));
    Check(
        io_uring_register(second, IORING_REGISTER_BUFFERS, spans + 1, 1) == -1 && errno == ENOMEM);
    Check(!close(first));
    Check(!io_uring_register(second, IORING_REGISTER_BUFFERS, spans + 1, 1));
    Check(!io_uring_register(second, IORING_UNREGISTER_BUFFERS, nullptr, 0));
    Check(!close(second));

    Check(!mlock(page, 1) && !munmap(page, 4096));
    Check(!mlock(page + 4096, 1) && !munmap(page + 4096, 4096));
    Check(!setrlimit(RLIMIT_MEMLOCK, &saved));
}

/**
 * @brief Verifies normal scheduling adjustments and rejection without mutation.
 */
void Priority() noexcept {
    Check(getpriority(PRIO_PROCESS, 0) == 0);
    const auto original = Limit(RLIMIT_NICE, 19);
    Check(!setpriority(PRIO_PROCESS, 0, 4));
    Check(setpriority(PRIO_PROCESS, 0, 0) == -1 && errno == EACCES);
    Check(getpriority(PRIO_PROCESS, 0) == 4);
    Check(!setrlimit(RLIMIT_NICE, &original) && !setpriority(PRIO_PROCESS, 0, 0));
}

/**
 * @brief Checks lock splitting, conflicts across fork and release on alias close.
 */
void Locks() noexcept {
    const int fd = open("/limits-lock", O_CREAT | O_EXCL | O_RDWR, 0600);
    Check(fd >= 0 && !unlink("/limits-lock"));
    const auto saved = Limit(RLIMIT_LOCKS, 1);
    flock      span{F_WRLCK, 0, 0, 100, 0};
    Check(!fcntl(fd, F_SETLK, &span));
    span = {F_UNLCK, 0, 30, 10, 0};
    Check(fcntl(fd, F_SETLK, &span) == -1 && errno == ENOLCK);

    const auto parent = getpid();
    const auto pid    = fork();
    if (!pid) {
        span.l_type = F_WRLCK;
        Check(fcntl(fd, F_SETLK, &span) == -1 && errno == EAGAIN);
        Check(
            !fcntl(fd, F_GETLK, &span) && span.l_type == F_WRLCK && span.l_pid == parent &&
            span.l_start == 0 && span.l_len == 100);
        _exit(0);
    }
    Collect(pid);

    const int alias = dup(fd);
    Check(alias >= 0 && !close(alias));
    span = {F_WRLCK, 0, 200, 1, 0};
    Check(!fcntl(fd, F_SETLK, &span));
    Check(!close(fd) && !setrlimit(RLIMIT_LOCKS, &saved));
}

/**
 * @brief Exercises a complete register note, short budgets and exclusive creation.
 */
void Core() noexcept {
    for (unsigned trial = 0; trial < 3; ++trial) {
        const auto pid = fork();
        if (!pid) {
            Limit(RLIMIT_CORE, trial ? 532 : 531);
            raise(SIGABRT);
            _exit(2);
        }

        int status = 0;
        Check(
            pid > 0 && waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) &&
            WTERMSIG(status) == SIGABRT && !!WCOREDUMP(status) == (trial == 1));
        const int fd = open("core", O_RDONLY);
        if (!trial) {
            Check(fd == -1 && errno == ENOENT);
            continue;
        }

        unsigned char bytes[533]{};
        Check(fd >= 0 && read(fd, bytes, sizeof(bytes)) == 532 && !close(fd));
        Check(
            bytes[0] == 127 && bytes[1] == 'E' && bytes[16] == 4 && bytes[18] == 183 &&
            bytes[140] == SIGABRT);
    }
    Check(!unlink("core"));
}

/**
 * @brief Synchronizes a cross-process limit change with a child blocked in read.
 */
void RemoteLimits() noexcept {
    int gate[2];
    Check(!pipe(gate));
    const int fd = open("/remote-lock", O_CREAT | O_EXCL | O_RDWR, 0600);
    Check(fd >= 0 && !unlink("/remote-lock"));
    auto* page = static_cast<char*>(
        mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Check(page != MAP_FAILED && !mlock(page, 4096));

    const auto child = fork();
    if (!child) {
        char token;
        Check(!close(gate[1]) && read(gate[0], &token, 1) == 1);
        Check(getpriority(PRIO_PROCESS, 0) == 5);
        Check(setpriority(PRIO_PROCESS, 0, 4) == -1 && errno == EACCES);
        Check(
            mmap(nullptr, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED &&
            errno == ENOMEM);

        /*
         * Fork keeps the mappings but leaves the parent's residency guarantee behind.
         */
        Check(!mlock(page + 4096, 1) && mlock(page, 1) == -1 && errno == ENOMEM);
        flock span{F_RDLCK, 0, 0, 0, 0};
        Check(fcntl(fd, F_SETLK, &span) == -1 && errno == ENOLCK);
        raise(SIGABRT);
        _exit(3);
    }

    Check(child > 0 && !close(gate[0]));
    const rlimit none{0, RLIM_INFINITY};
    const rlimit onePage{4096, RLIM_INFINITY};
    const rlimit dump{532, RLIM_INFINITY};
    Check(!setpriority(PRIO_PROCESS, child, 5));
    Check(!prlimit(child, RLIMIT_NICE, &none, nullptr));
    Check(!prlimit(child, RLIMIT_MEMLOCK, &onePage, nullptr));
    Check(!prlimit(child, RLIMIT_RSS, &none, nullptr));
    Check(!prlimit(child, RLIMIT_LOCKS, &none, nullptr));
    Check(!prlimit(child, RLIMIT_CORE, &dump, nullptr));
    Check(write(gate[1], "x", 1) == 1 && !close(gate[1]));

    int status = 0;
    Check(
        waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT &&
        WCOREDUMP(status));
    Check(!unlink("core") && !close(fd) && !munmap(page, 8192));
    Check(getpriority(PRIO_PROCESS, 0) == 0);
}

void Environment() noexcept {
    char buffer[] = "copy";
    Check(!setenv("TEST", buffer, 1));
    buffer[0] = 'x';
    Check(!setenv("TEST", "unchanged", 0) && MatchesText(getenv("TEST"), "copy"));
    char borrowed[] = "TEST=abc";
    Check(!putenv(borrowed));
    borrowed[5] = 'z';
    Check(MatchesText(getenv("TEST"), "zbc"));
    Check(!setenv("TEST", getenv("TEST"), 1) && getenv("TEST") != borrowed + 5);
    Check(!unsetenv("TEST") && !getenv("TEST") && !unsetenv("TEST"));
}

constexpr char     kName[] = "/ipc-object";
constexpr unsigned kPage   = 4096;

unsigned* Map(int fd, int access = PROT_READ | PROT_WRITE) noexcept {
    void* view = mmap(nullptr, kPage, access, MAP_SHARED, fd, 0);
    Check(view != MAP_FAILED);
    return static_cast<unsigned*>(view);
}

int Create() noexcept {
    const int fd = shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600);
    Check(fd >= 0 && fcntl(fd, F_GETFD) == FD_CLOEXEC && !ftruncate(fd, kPage));
    return fd;
}

void Lifetime() noexcept {
    int   fd  = Create();
    auto* old = Map(fd);
    Check(!*old && !close(fd));
    *old = 123;
    Check(!shm_unlink(kName));
    fd          = Create();
    auto* fresh = Map(fd);
    Check(!*fresh && *old == 123);
    *fresh = 789;
    Check(*old == 123 && !close(fd) && !shm_unlink(kName));
    Check(!munmap(fresh, kPage) && !munmap(old, kPage));
}

void Shared() noexcept {
    Check(shm_open("invalid", O_RDONLY, 0) == -1 && errno == EINVAL);
    Check(shm_unlink("/a/b") == -1 && errno == EINVAL);
    rlimit limit{};
    Check(!getrlimit(RLIMIT_NOFILE, &limit));
    const rlimit none{0, limit.rlim_max};
    Check(!setrlimit(RLIMIT_NOFILE, &none));
    Check(shm_open(kName, O_CREAT | O_RDWR, 0600) == -1 && errno == EMFILE);
    Check(!setrlimit(RLIMIT_NOFILE, &limit));
    Check(shm_unlink(kName) == -1 && errno == ENOENT);
    int fd = Create();
    Check(shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600) == -1 && errno == EEXIST);
    Check(open(kName, O_RDONLY) == -1 && errno == ENOENT);
    auto* view = Map(fd);
    *view      = 37;
    Check(!close(fd));
    auto child = fork();
    if (!child) {
        Check(!munmap(view, kPage));
        const int other = shm_open(kName, O_RDWR, 0);
        Check(other >= 0);
        auto* alias = Map(other);
        Check(!close(other) && *alias == 37);
        *alias = 42;
        _exit(0);
    }
    Collect(child);
    Check(*view == 42 && !munmap(view, kPage));
    fd = shm_open(kName, O_RDONLY, 0);
    Check(
        fd >= 0 && mmap(nullptr, kPage, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) == MAP_FAILED &&
        errno == EACCES);
    auto* readOnly = Map(fd, PROT_READ);
    Check(*readOnly == 42 && !munmap(readOnly, kPage) && !close(fd));
    fd = shm_open(kName, O_TRUNC | O_RDWR, 0);
    Check(fd >= 0 && lseek(fd, 0, SEEK_END) == 0 && !close(fd) && !shm_unlink(kName));
    for (int i = 0; i < 70; ++i) {
        Lifetime();
    }
}

void Queues() noexcept {
    timespec resolution{};
    Check(
        !clock_getres(CLOCK_REALTIME, &resolution) && !resolution.tv_sec && resolution.tv_nsec > 0);
    auto wake = Deadline(2);
    Check(!clock_nanosleep(CLOCK_REALTIME, TIMER_ABSTIME, &wake, nullptr));
    Check(Now(CLOCK_REALTIME) >= static_cast<uint64_t>(wake.tv_sec) * 1000000000 + wake.tv_nsec);
    const mq_attr attr{0, 1, 8, 0};
    const auto    queue = mq_open(kName, O_CREAT | O_RDWR | O_EXCL, 0600, &attr);
    Check(queue >= 0 && !mq_unlink(kName));
    char           data[8]{};
    unsigned       priority = 0;
    const timespec past{};
    const timespec invalid{0, 1000000000};
    Check(mq_timedreceive(queue, data, 8, nullptr, &invalid) == -1 && errno == EINVAL);
    Check(mq_timedreceive(queue, data, 8, nullptr, &past) == -1 && errno == ETIMEDOUT);
    Check(!mq_timedsend(queue, "A", 1, 6, &past));
    auto expiry = Deadline(3);
    Check(mq_timedsend(queue, "B", 1, 7, &expiry) == -1 && errno == ETIMEDOUT);
    Check(
        Now(CLOCK_REALTIME) >= static_cast<uint64_t>(expiry.tv_sec) * 1000000000 + expiry.tv_nsec);
    Check(
        mq_timedreceive(queue, data, 8, &priority, &past) == 1 && data[0] == 'A' && priority == 6);
    const mq_attr nonblock{O_NONBLOCK, 0, 0, 0};
    Check(!mq_setattr(queue, &nonblock, nullptr));
    Check(mq_timedreceive(queue, data, 8, nullptr, &past) == -1 && errno == EAGAIN);
    Check(!mq_setattr(queue, &attr, nullptr));
    Measure([&] {
        auto limit = Deadline(2);
        Check(mq_timedreceive(queue, data, 8, nullptr, &limit) == -1 && errno == ETIMEDOUT);
        Check(
            Now(CLOCK_REALTIME) >=
            static_cast<uint64_t>(limit.tv_sec) * 1000000000 + limit.tv_nsec);
    });
    const auto child = fork();
    if (!child) {
        timespec delay{0, 3000000};
        Check(!nanosleep(&delay, nullptr) && !mq_send(queue, "Q", 1, 3));
        _exit(0);
    }
    expiry = Deadline(1000);
    Check(
        mq_timedreceive(queue, data, 8, &priority, &expiry) == 1 && data[0] == 'Q' &&
        priority == 3);
    Collect(child);
    Check(!mq_send(queue, "R", 1, 1));
    const auto reader = fork();
    if (!reader) {
        timespec delay{0, 3000000};
        Check(
            !nanosleep(&delay, nullptr) && mq_receive(queue, data, 8, nullptr) == 1 &&
            data[0] == 'R');
        _exit(0);
    }
    expiry = Deadline(1000);
    Check(!mq_timedsend(queue, "S", 1, 2, &expiry));
    Collect(reader);
    Check(mq_receive(queue, data, 8, &priority) == 1 && data[0] == 'S' && priority == 2);
    Check(!mq_close(queue));
}

}  // namespace

int UserMain(int, char**, char**) noexcept {
    Check(setenv("bad=name", "x", 1) == -1 && errno == EINVAL);
    Check(unsetenv("") == -1 && errno == EINVAL);
    Check(!clearenv() && !getenv("PATH"));
    Measure([] {
        for (int i = 0; i < 64; ++i) {
            Environment();
        }
    });
    Check(!setenv("A", "B=inside", 1) && !putenv(getenv("A")));
    Check(!unsetenv("A") && MatchesText(getenv("B"), "inside") && !unsetenv("B"));
    Check(!setenv("A", "A", 1) && !setenv("B", "kept", 1) && !unsetenv(getenv("A")));
    Check(!getenv("A") && MatchesText(getenv("B"), "kept"));
    Check(!setenv("TEST", "parent", 1));
    const auto pid = fork();
    if (!pid) {
        Check(!setenv("TEST", "child", 1) && MatchesText(getenv("TEST"), "child"));
        _exit(0);
    }
    Collect(pid);
    Check(MatchesText(getenv("TEST"), "parent") && !clearenv());
    Shared();
    Measure(Lifetime);
    Queues();
    Measure(Resident);
    Measure(Pin);
    Measure(Priority);
    Measure(Locks);
    Measure(Core);
    RemoteLimits();
    Measure([] { Check(XOS::MiniOS::Benchmark::DescriptorInheritance()); });
    Check(Print(1, "ipc OK\n"));
    return 0;
}
