/**
 * @file kernel-bench.c
 * @brief Shared kernel comparison workload. Each result is the median of five batch means in ns/op.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/semaphore.h"
#include "user/include/mqueue.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/un.h"
#include "user/include/netinet/in.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/timerfd.h"
#include "user/include/stdlib.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/sys/resource.h"
#include "user/include/errno.h"
#include "user/include/sys/uio.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/syscall.h>
#include <semaphore.h>
#include <mqueue.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#ifdef MINIOS_COMPARE
#include <sys/reboot.h>
#include <net/if.h>
#include <sys/ioctl.h>

void CheckEvents(void);
#endif
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <errno.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
#endif

#include <stdint.h>

enum {
    kSamples    = 5,
    kIterations = 1000,
    kWarmup     = 50
};

static int requests[2];
static int replies[2];
static int counter;
static int events;

/*
 * Keep the checked descriptor open throughout the query batch.
 */
static void QueryState(void) {
    struct sched_param param;
    struct timespec    interval;
#ifdef MINIOS_NATIVE_POSIX
    const int policy   = sched_getscheduler(0);
    const int priority = sched_getparam(0, &param);
#else
    const long policy   = syscall(SYS_sched_getscheduler, 0);
    const long priority = syscall(SYS_sched_getparam, 0, &param);
#endif
    if (fcntl(requests[0], F_GETFD) != 0 || policy != SCHED_OTHER || priority ||
        param.sched_priority || sched_rr_get_interval(0, &interval)) {
        _exit(27);
    }
}

static void EventRoundTrip(void) {
    struct epoll_event output;
    eventfd_t          value;
    if (eventfd_write(counter, 1) || epoll_wait(events, &output, 1, 0) != 1 ||
        output.data.fd != counter || eventfd_read(counter, &value) || value != 1) {
        _exit(12);
    }
}

static uint64_t Now(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        _exit(1);
    }
    return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static int bootTimer;

/*
 * Force an immediate absolute expiration without measuring host wakeup latency.
 */
static void ExpiredBootTimer(void) {
    const struct itimerspec spec = {
        {0, 0},
        {0, 1}
    };
    uint64_t ticks;
    if (timerfd_settime(bootTimer, TFD_TIMER_ABSTIME, &spec, 0) ||
        read(bootTimer, &ticks, sizeof(ticks)) != sizeof(ticks) || ticks != 1) {
        _exit(107);
    }
}

void MeasureResources(void (*measure)(const char*, void (*)(void)));
void MeasureResourceUpdates(void (*measure)(const char*, void (*)(void)));
void MeasureIdentity(void (*measure)(const char*, void (*)(void)));
void MeasureDetach(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureSync(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureSignals(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
#ifdef MINIOS_NATIVE_POSIX
void MeasureNamedSemaphore(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
#endif
void MeasureReadiness(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureResize(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureShared(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureFork(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureCancel(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void CheckReplacement(int argc, char** argv, char** envp);
void MeasureExec(
    void (*measure)(const char*, void (*)(void), unsigned, unsigned),
    const char* path);
void MeasurePolicy(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureTerminal(void (*batches)(const char*, void (*)(void), unsigned, unsigned));
void MeasureNetwork(
    void (*measure)(const char*, void (*)(void)),
    void (*batches)(const char*, void (*)(void), unsigned, unsigned));
void MeasureTimedQueue(void (*measure)(const char*, void (*)(void)));

static mqd_t messages;

static void MessagePair(void) {
    char     data[16];
    unsigned priority;
    if (mq_send(messages, "data", 4, 7) ||
        mq_receive(messages, data, sizeof(data), &priority) != 4 || priority != 7 ||
        data[0] != 'd' || data[1] != 'a' || data[2] != 't' || data[3] != 'a') {
        _exit(103);
    }
}

/*
 * Shared negative and cross-process cases run outside the timed interval.
 */
static void CheckMessages(void) {
    struct mq_attr attr = {.mq_maxmsg = 3, .mq_msgsize = 8};
    char           buffer[8];
    unsigned       priority;
    mqd_t          queue = mq_open("/priority", O_CREAT | O_RDWR | O_EXCL, 0600, &attr);
    mqd_t          other = mq_open("/priority", O_RDWR | O_NONBLOCK);
    if (queue < 0 || other < 0 ||
        mq_open("/priority", O_CREAT | O_EXCL | O_RDWR, 0600, &attr) != -1 || errno != EEXIST ||
        mq_receive(other, buffer, sizeof(buffer), 0) != -1 || errno != EAGAIN ||
        mq_send(queue, "a", 1, 2) || mq_send(queue, "b", 1, 5) || mq_send(queue, "c", 1, 5) ||
        mq_send(other, "d", 1, 1) != -1 || errno != EAGAIN ||
        mq_receive(queue, buffer, 1, 0) != -1 || errno != EMSGSIZE ||
        mq_receive(queue, buffer, sizeof(buffer), &priority) != 1 || buffer[0] != 'b' ||
        priority != 5 || mq_receive(other, buffer, sizeof(buffer), &priority) != 1 ||
        buffer[0] != 'c' || priority != 5 ||
        mq_receive(other, buffer, sizeof(buffer), &priority) != 1 || buffer[0] != 'a' ||
        priority != 2 || mq_unlink("/priority") || mq_open("/priority", O_RDONLY) != -1 ||
        errno != ENOENT) {
        _exit(106);
    }
    pid_t child = fork();
    if (!child) {
        _exit(mq_send(other, "x", 1, 17) != 0);
    }
    int status;
    if (child < 0 || mq_receive(queue, buffer, sizeof(buffer), &priority) != 1 || priority != 17 ||
        buffer[0] != 'x' || waitpid(child, &status, 0) != child || status || mq_close(queue) ||
        mq_close(other)) {
        _exit(107);
    }
}

static void SmallBlock(void) {
    unsigned char* bytes = malloc(64);
    if (!bytes) {
        _exit(11);
    }
    bytes[63] = 1;
    __asm__ volatile("" : : "r"(bytes) : "memory");
    free(bytes);
}

static void TouchPrivatePage(unsigned char value) {
    volatile unsigned char* page =
        mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (page == MAP_FAILED || page[0] || page[4095]) {
        _exit(2);
    }
    page[0]    = value;
    page[4095] = value;
    if (page[0] != value || page[4095] != value || munmap((void*)page, 4096)) {
        _exit(3);
    }
}

static void MapPage(void) {
    TouchPrivatePage(1);
}

/*
 * Reserve a guarded stack and commit only the two pages actually written.
 */
static void GuardedStack(void) {
    enum {
        page = 4096,
        span = 33 * page
    };

    unsigned char* base = mmap(0, span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED || mprotect(base + page, span - page, PROT_READ | PROT_WRITE)) {
        _exit(25);
    }
    volatile unsigned char* bytes = base;
    bytes[page]                   = 17;
    bytes[span - page]            = 23;
    if (bytes[page] != 17 || bytes[2 * page] != 0 || munmap(base, span)) {
        _exit(26);
    }
}

static void VectorTransfer(void) {
    char               input[] = "12345678";
    char               output[8];
    const struct iovec source[] = {
        {    input, 4},
        {input + 4, 4}
    };
    const struct iovec dest[] = {
        {    output, 4},
        {output + 4, 4}
    };
    if (writev(requests[1], source, 2) != 8 || readv(requests[0], dest, 2) != 8 ||
        output[0] != '1' || output[7] != '8') {
        _exit(4);
    }
}

static void* Echo(void* context) {
    char byte;
    for (unsigned i = 0; i < kWarmup + kSamples * kIterations; ++i) {
        if (read(requests[0], &byte, 1) != 1 || write(replies[1], &byte, 1) != 1) {
            _exit(5);
        }
    }
    return context;
}

static void RoundTrip(void) {
    char byte;
    if (write(requests[1], "a", 1) != 1 || read(replies[0], &byte, 1) != 1 || byte != 'a') {
        _exit(6);
    }
}

/*
 * A gate per worker prevents a fast thread taking two shares of the same batch.
 */
enum {
    kWorkers = 8
};

static sem_t         start[kWorkers], finished;
static unsigned      uneven;
static int           imageFd;
static unsigned char reference[4096];

static void* YieldWorker(void* context) {
    for (unsigned batch = 0; batch <= kSamples; ++batch) {
        if (sem_wait(context)) {
            _exit(14);
        }
        unsigned count = batch ? kIterations : kWarmup;
        if (uneven == 3) {
            const int signal = ((sem_t*)context - start) % 2 ? SIGUSR1 : SIGUSR2;
            sigset_t  set, old, blocked;
            if (sigemptyset(&set) || sigaddset(&set, signal)) {
                _exit(91);
            }
            for (unsigned i = 0; i < count; ++i) {
                if (pthread_sigmask(SIG_BLOCK, &set, &old) ||
                    pthread_sigmask(SIG_SETMASK, &old, &blocked) || sigismember(&old, signal) ||
                    sigismember(&blocked, signal) != 1 ||
                    sigismember(&blocked, signal == SIGUSR1 ? SIGUSR2 : SIGUSR1)) {
                    _exit(92);
                }
            }
            count = 0;
        } else if (uneven == 2) {
            /*
             * Read distinct slices of the same read-only executable. Verify every
             * byte and leave the shared open description's cursor untouched.
             */
            const unsigned slot = (sem_t*)context - start;
            unsigned char  bytes[256];
            for (unsigned i = 0; i < count; ++i) {
                unsigned offset = ((i + slot) % 16) * sizeof(bytes);
                if (pread(imageFd, bytes, sizeof(bytes), offset) != sizeof(bytes)) {
                    _exit(56);
                }
                for (unsigned j = 0; j < sizeof(bytes); ++j) {
                    if (bytes[j] != reference[offset + j]) {
                        _exit(57);
                    }
                }
            }
            count = 0;
        } else if (uneven) {
            /*
             * Four short jobs leave their CPUs available to the four longer ones.
             */
            const unsigned shortJob = count / 4;
            count = (sem_t*)context < start + kWorkers / 2 ? shortJob : 2 * count - shortJob;
        }
        for (unsigned i = 0; i < count; ++i) {
            if (sched_yield()) {
                _exit(15);
            }
        }
        if (sem_post(&finished)) {
            _exit(16);
        }
    }
    return 0;
}

static void YieldBatch(void) {
    for (unsigned i = 0; i < kWorkers; ++i) {
        if (sem_post(&start[i])) {
            _exit(17);
        }
    }
    for (unsigned i = 0; i < kWorkers; ++i) {
        if (sem_wait(&finished)) {
            _exit(18);
        }
    }
}

static void Report(const char* name, uint64_t value) {
    char     line[64];
    unsigned length = 0;
    while (*name) {
        line[length++] = *name++;
    }
    line[length++] = ' ';
    unsigned first = length;
    do {
        line[length++] = '0' + value % 10;
        value /= 10;
    } while (value);
    for (unsigned last = length - 1; first < last; ++first, --last) {
        char swap   = line[first];
        line[first] = line[last];
        line[last]  = swap;
    }
    line[length++] = '\n';
    if (write(1, line, length) != (ssize_t)length) {
        _exit(7);
    }
}

/*
 * Read the monotonic clock only at batch boundaries.
 */
static void MeasureBatches(
    const char* name,
    void (*operation)(void),
    unsigned iterations,
    unsigned operations) {
    uint64_t samples[kSamples];
    for (unsigned sample = 0; sample < kSamples; ++sample) {
        const uint64_t begin = Now();
        for (unsigned i = 0; i < iterations; ++i) {
            operation();
        }
        const uint64_t elapsed = Now() - begin;
        unsigned       index   = sample;
        while (index && samples[index - 1] > elapsed) {
            samples[index] = samples[index - 1];
            --index;
        }
        samples[index] = elapsed;
    }
    Report(name, samples[kSamples / 2] / operations);
}

static void Measure(const char* name, void (*operation)(void)) {
    for (unsigned i = 0; i < kWarmup; ++i) {
        operation();
    }
    MeasureBatches(name, operation, kIterations, kIterations);
}

/*
 * One parent and three children keep independent page tables across all samples.
 */
enum {
    kChildren = 3
};

static sem_t*   gates;
static unsigned mapCount;

static void MapBatch(void) {
    for (unsigned child = 0; child < kChildren; ++child) {
        if (sem_post(gates + child)) {
            _exit(41);
        }
    }
    for (unsigned i = 0; i < mapCount; ++i) {
        TouchPrivatePage(1);
    }
    for (unsigned child = 0; child < kChildren; ++child) {
        if (sem_wait(gates + kChildren)) {
            _exit(42);
        }
    }
}

static void MeasureParallelMapping(void) {
    int children[kChildren];
    gates = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (gates == MAP_FAILED) {
        _exit(43);
    }
    for (unsigned i = 0; i <= kChildren; ++i) {
        if (sem_init(gates + i, 1, 0)) {
            _exit(44);
        }
    }
    for (unsigned child = 0; child < kChildren; ++child) {
        children[child] = fork();
        if (children[child] < 0) {
            _exit(45);
        }
        if (!children[child]) {
            for (unsigned batch = 0; batch <= kSamples; ++batch) {
                if (sem_wait(gates + child)) {
                    _exit(46);
                }
                const unsigned count = batch ? kIterations : kWarmup;
                for (unsigned i = 0; i < count; ++i) {
                    TouchPrivatePage((unsigned char)(child + 2));
                }
                if (sem_post(gates + kChildren)) {
                    _exit(47);
                }
            }
            _exit(0);
        }
    }
    mapCount = kWarmup;
    MapBatch();
    mapCount = kIterations;
    MeasureBatches("map-4-processes", MapBatch, 1, (kChildren + 1) * kIterations);
    for (unsigned i = 0; i < kChildren; ++i) {
        int status;
        if (waitpid(children[i], &status, 0) != children[i] || status) {
            _exit(48);
        }
    }
    for (unsigned i = 0; i <= kChildren; ++i) {
        if (sem_destroy(gates + i)) {
            _exit(49);
        }
    }
    if (munmap(gates, 4096)) {
        _exit(50);
    }
}

/*
 * Map eight file pages, touch two, then verify persistence through the descriptor.
 */
static int           mappedFile;
static unsigned char fileSequence;

static void TouchFilePages(void) {
    volatile unsigned char* pages =
        mmap(0, 32768, PROT_READ | PROT_WRITE, MAP_SHARED, mappedFile, 0);
    if (pages == MAP_FAILED || pages[32767] != 0 || pages[0] != fileSequence) {
        _exit(67);
    }
    pages[0] = ++fileSequence;
    unsigned char stored;
    if (munmap((void*)pages, 32768) || pread(mappedFile, &stored, 1, 0) != 1 ||
        stored != fileSequence) {
        _exit(68);
    }
}

/*
 * Verify a dirty shared byte through the descriptor while its mapping is still live.
 */
static unsigned char* sharedPage;

static void SyncSharedPage(void) {
    const unsigned char value = ++fileSequence;
    sharedPage[107]           = value;
    unsigned char stored;
    if (msync(sharedPage, 4096, MS_SYNC) || pread(mappedFile, &stored, 1, 107) != 1 ||
        stored != value) {
        _exit(93);
    }
}

/*
 * Split the two syscalls and repeat the original pair with unrelated resident pages.
 */
static void StoreAndSync(void) {
    sharedPage[107] = ++fileSequence;
    if (msync(sharedPage, 4096, MS_SYNC)) {
        _exit(109);
    }
}

static void CheckSharedByte(void) {
    unsigned char stored;
    if (pread(mappedFile, &stored, 1, 107) != 1 || stored != fileSequence) {
        _exit(110);
    }
}

static void MeasureSharedCache(void) {
    mappedFile = open("/shared-cache", O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (mappedFile < 0 || ftruncate(mappedFile, 16 * 4096)) {
        _exit(111);
    }
    sharedPage = mmap(0, 16 * 4096, PROT_READ | PROT_WRITE, MAP_SHARED, mappedFile, 0);
    if (sharedPage == MAP_FAILED) {
        _exit(112);
    }
    StoreAndSync();
    MeasureBatches("msync-store", StoreAndSync, 64, 64);
    CheckSharedByte();
    MeasureBatches("pread-shared-byte", CheckSharedByte, 64, 64);
    for (unsigned i = 1; i < 16; ++i) {
        sharedPage[i * 4096 + 29] = (unsigned char)i;
    }
    SyncSharedPage();
    MeasureBatches("msync-resident-16", SyncSharedPage, 64, 64);
    if (munmap(sharedPage, 16 * 4096)) {
        _exit(113);
    }
    CheckSharedByte();
    for (unsigned i = 1; i < 16; ++i) {
        unsigned char value;
        if (pread(mappedFile, &value, 1, i * 4096 + 29) != 1 || value != i) {
            _exit(114);
        }
    }
    if (close(mappedFile) || unlink("/shared-cache")) {
        _exit(115);
    }
}

/*
 * Keep one listener alive while measuring connect, accept and both closes.
 */
static const struct sockaddr_un localName = {.sun_family = AF_UNIX, .sun_path = "/bench.sock"};
static int                      localListener, localClient, localReceiver, localCounter;

static void ConnectLocal(void) {
    int client = socket(AF_UNIX, SOCK_STREAM, 0);
    if (client < 0 || connect(client, (const struct sockaddr*)&localName, sizeof(localName))) {
        _exit(116);
    }
    int accepted = accept(localListener, 0, 0);
    if (accepted < 0 || close(client) || close(accepted)) {
        _exit(117);
    }
}

/*
 * A transferred descriptor must operate on the same counter as the sender.
 */
static void PassRight(void) {
    union {
        /**
         * @brief Alignment required for the ancillary header.
         */
        struct cmsghdr header;

        /**
         * @brief Control storage for a single transferred descriptor.
         */
        unsigned char bytes[CMSG_SPACE(sizeof(int))];
    } control = {0};

    char          byte    = 'K';
    struct iovec  vector  = {&byte, 1};
    struct msghdr message = {
        .msg_iov        = &vector,
        .msg_iovlen     = 1,
        .msg_control    = control.bytes,
        .msg_controllen = sizeof(control)};
    struct cmsghdr* header = CMSG_FIRSTHDR(&message);
    header->cmsg_len       = CMSG_LEN(sizeof(int));
    header->cmsg_level     = SOL_SOCKET;
    header->cmsg_type      = SCM_RIGHTS;
    __builtin_memcpy(CMSG_DATA(header), &localCounter, sizeof(int));
    if (sendmsg(localClient, &message, 0) != 1) {
        _exit(118);
    }
    byte             = 0;
    header->cmsg_len = 0;
    if (recvmsg(localReceiver, &message, MSG_CMSG_CLOEXEC) != 1 || byte != 'K' ||
        (message.msg_flags & MSG_CTRUNC) || header->cmsg_len != CMSG_LEN(sizeof(int)) ||
        header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) {
        _exit(119);
    }
    int       received;
    eventfd_t value;
    __builtin_memcpy(&received, CMSG_DATA(header), sizeof(received));
    if (received == localCounter || fcntl(received, F_GETFD) != FD_CLOEXEC ||
        eventfd_write(received, 7) || eventfd_read(localCounter, &value) || value != 7 ||
        close(received)) {
        _exit(120);
    }
}

static void MeasureLocalRights(void) {
    localListener = socket(AF_UNIX, SOCK_STREAM, 0);
    if (localListener < 0 ||
        bind(localListener, (const struct sockaddr*)&localName, sizeof(localName)) ||
        listen(localListener, 4)) {
        _exit(121);
    }
    ConnectLocal();
    MeasureBatches("unix-path-connect", ConnectLocal, 64, 64);
    localClient = socket(AF_UNIX, SOCK_STREAM, 0);
    if (localClient < 0 ||
        connect(localClient, (const struct sockaddr*)&localName, sizeof(localName))) {
        _exit(122);
    }
    localReceiver = accept(localListener, 0, 0);
    localCounter  = eventfd(0, EFD_NONBLOCK);
    if (localReceiver < 0 || localCounter < 0) {
        _exit(123);
    }
    PassRight();
    MeasureBatches("unix-pass-right", PassRight, 64, 64);
    if (close(localCounter) || close(localClient) || close(localReceiver) || close(localListener) ||
        unlink(localName.sun_path)) {
        _exit(124);
    }
}

static pid_t         limitChild;
static struct rlimit originalLimit;
static struct rlimit changedLimit;

static int ChildLimit(const struct rlimit* next, struct rlimit* previous) {
#ifdef MINIOS_NATIVE_POSIX
    return prlimit(limitChild, RLIMIT_NOFILE, next, previous);
#else
    return (int)syscall(SYS_prlimit64, limitChild, RLIMIT_NOFILE, next, previous);
#endif
}

/*
 * Each iteration changes the child and restores both inherited bounds.
 */
static void ExchangeChildLimit(void) {
    struct rlimit old;
    if (ChildLimit(&changedLimit, &old) || old.rlim_cur != originalLimit.rlim_cur ||
        old.rlim_max != originalLimit.rlim_max || ChildLimit(&originalLimit, &old) ||
        old.rlim_cur != changedLimit.rlim_cur || old.rlim_max != originalLimit.rlim_max) {
        _exit(97);
    }
}

static void MeasureChildLimit(void) {
    int gate[2];
    if (getrlimit(RLIMIT_NOFILE, &originalLimit) || originalLimit.rlim_cur <= 32 || pipe(gate)) {
        _exit(98);
    }
    changedLimit          = originalLimit;
    changedLimit.rlim_cur = 32;
    limitChild            = fork();
    if (!limitChild) {
        struct rlimit current;
        char          go;
        if (close(gate[1]) || read(gate[0], &go, 1) != 0 || getrlimit(RLIMIT_NOFILE, &current) ||
            current.rlim_cur != 32 || current.rlim_max != originalLimit.rlim_max) {
            _exit(99);
        }
        _exit(0);
    }
    struct rlimit observed;
    if (limitChild < 0 || close(gate[0]) || ChildLimit(0, &observed) ||
        observed.rlim_cur != originalLimit.rlim_cur) {
        _exit(100);
    }
#ifdef MINIOS_NATIVE_POSIX
    if (ChildLimit(&changedLimit, (struct rlimit*)(uintptr_t)1) != -1 || errno != EFAULT ||
        ChildLimit(0, &observed) || observed.rlim_cur != originalLimit.rlim_cur) {
        _exit(101);
    }
#endif
    Measure("prlimit-child", ExchangeChildLimit);
    int status;
    if (ChildLimit(&changedLimit, 0) || getrlimit(RLIMIT_NOFILE, &observed) ||
        observed.rlim_cur != originalLimit.rlim_cur || close(gate[1]) ||
        waitpid(limitChild, &status, 0) != limitChild || status || ChildLimit(0, &observed) != -1 ||
        errno != ESRCH) {
        _exit(102);
    }
}

/*
 * Keep every thread alive until the last slot has been allocated.
 */
static sem_t burstGate;

static void* BurstWorker(void* cookie) {
    return sem_wait(&burstGate) ? 0 : cookie;
}

static void ThreadBurst(void) {
    enum {
        kBurst = 20
    };

    pthread_t threads[kBurst];
    if (sem_init(&burstGate, 0, 0)) {
        _exit(60);
    }
#ifndef MINIOS_NATIVE_POSIX
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) || pthread_attr_setstacksize(&attributes, 16384)) {
        _exit(61);
    }
    const pthread_attr_t* options = &attributes;
#else
    const pthread_attr_t* options = 0;
#endif
    for (unsigned i = 0; i < kBurst; ++i) {
        if (pthread_create(&threads[i], options, BurstWorker, &threads[i])) {
            _exit(62);
        }
    }
    for (unsigned i = 0; i < kBurst; ++i) {
        if (sem_post(&burstGate)) {
            _exit(63);
        }
    }
    for (unsigned i = kBurst; i; --i) {
        void* result;
        if (pthread_join(threads[i - 1], &result) || result != &threads[i - 1]) {
            _exit(64);
        }
    }
#ifndef MINIOS_NATIVE_POSIX
    if (pthread_attr_destroy(&attributes)) {
        _exit(65);
    }
#endif
    if (sem_destroy(&burstGate)) {
        _exit(66);
    }
}

static void MeasureScheduling(unsigned skew) {
    uneven = skew;
    pthread_t workers[kWorkers];
    if (sem_init(&finished, 0, 0)) {
        _exit(19);
    }
    for (unsigned i = 0; i < kWorkers; ++i) {
        if (sem_init(&start[i], 0, 0) || pthread_create(&workers[i], 0, YieldWorker, &start[i])) {
            _exit(20);
        }
    }
    YieldBatch();
    const char* labels[] = {
        "yield-8-threads", "yield-uneven", "pread-8-threads", "sigmask-8-threads"};
    const char* label = labels[skew];
    MeasureBatches(label, YieldBatch, 1, kWorkers * kIterations);
    for (unsigned i = 0; i < kWorkers; ++i) {
        if (pthread_join(workers[i], 0) || sem_destroy(&start[i])) {
            _exit(21);
        }
    }
    if (sem_destroy(&finished)) {
        _exit(22);
    }
}

/*
 * Check payload visibility as well as progress across futex waits and wakes.
 */
static sem_t    sent, received;
static unsigned sequence, payload;

static void* Reply(void* context) {
    for (unsigned i = 1; i <= kSamples * kIterations + kWarmup; ++i) {
        if (sem_wait(&sent) || payload != i) {
            _exit(51);
        }
        payload = ~i;
        if (sem_post(&received)) {
            _exit(52);
        }
    }
    return context;
}

static void Exchange(void) {
    payload = ++sequence;
    if (sem_post(&sent) || sem_wait(&received) || payload != ~sequence) {
        _exit(53);
    }
}

static void MeasureSemaphore(const char* label) {
    sequence = 0;
    pthread_t worker;
    void*     result = 0;
    if (sem_init(&sent, 0, 0) || sem_init(&received, 0, 0) ||
        pthread_create(&worker, 0, Reply, &sent)) {
        _exit(54);
    }
    Measure(label, Exchange);
    if (pthread_join(worker, &result) || result != &sent || sem_destroy(&sent) ||
        sem_destroy(&received)) {
        _exit(55);
    }
}

static void MeasureLocal(const char* label, int kind) {
    if (socketpair(AF_UNIX, kind, 0, requests)) {
        _exit(23);
    }
    Measure(label, VectorTransfer);
    if (close(requests[0]) || close(requests[1])) {
        _exit(24);
    }
}

/*
 * Extend both ELF images past their historical fixed mapping prefixes.
 */
static _Alignas(4096) volatile unsigned char zeroData[544 * 1024];

static void ForkBss(void) {
    int pid = fork();
    if (pid == 0) {
        if (zeroData[0] != 7 || zeroData[4096] || zeroData[sizeof(zeroData) - 1]) {
            _exit(38);
        }
        zeroData[0]                    = 9;
        zeroData[4096]                 = 11;
        zeroData[sizeof(zeroData) - 1] = 13;
        _exit(zeroData[0] == 9 && zeroData[4096] == 11 && !zeroData[8192] ? 0 : 39);
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || status || zeroData[0] != 7 ||
        zeroData[4096] || zeroData[sizeof(zeroData) - 1]) {
        _exit(40);
    }
}

/*
 * Hold more children than the inline process table can accommodate.
 */
static void ProcessBurst(void) {
    enum {
        kChildren = 7
    };

    int gate[2];
    int children[kChildren];
    if (pipe(gate)) {
        _exit(71);
    }
    for (unsigned i = 0; i < kChildren; ++i) {
        int child = fork();
        if (child == 0) {
            char byte;
            zeroData[4096] = (unsigned char)(i + 1);
            _exit(
                close(gate[1]) || read(gate[0], &byte, 1) != 0 || zeroData[4096] != i + 1 ? 72 : 0);
        }
        if (child < 0) {
            _exit(73);
        }
        children[i] = child;
    }
    if (close(gate[0]) || close(gate[1])) {
        _exit(74);
    }
    for (unsigned i = kChildren; i; --i) {
        int status;
        if (waitpid(children[i - 1], &status, 0) != children[i - 1] || status || zeroData[4096]) {
            _exit(75);
        }
    }
}

static int                receiver;
static int                sender;
static struct sockaddr_in endpoint;

static void UdpBurst(void) {
    for (int i = 0; i < 16; ++i) {
        if (sendto(sender, &i, sizeof(i), 0, (struct sockaddr*)&endpoint, sizeof(endpoint)) !=
            sizeof(i)) {
            _exit(76);
        }
    }
    for (int i = 0; i < 16; ++i) {
        int value;
        if (read(receiver, &value, sizeof(value)) != sizeof(value) || value != i) {
            _exit(77);
        }
    }
}

static void MeasureUdp(void) {
    receiver = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    sender   = socket(AF_INET, SOCK_DGRAM, 0);
#ifdef MINIOS_COMPARE
    /*
     * The reference kernel initramfs has no service to bring up its loopback interface.
     */
    struct ifreq loopback = {.ifr_name = "lo"};
    if (getpid() == 1 && ioctl(sender, SIOCGIFFLAGS, &loopback) == 0 &&
        !(loopback.ifr_flags & IFF_UP)) {
        loopback.ifr_flags |= IFF_UP;
        if (ioctl(sender, SIOCSIFFLAGS, &loopback)) {
            _exit(78);
        }
    }
#endif
    endpoint.sin_family      = AF_INET;
    endpoint.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    endpoint.sin_port        = htons(31907);
    int       budget         = 32768;
    socklen_t length         = sizeof(budget);
    if (receiver < 0 || sender < 0 ||
        setsockopt(receiver, SOL_SOCKET, SO_RCVBUF, &budget, sizeof(budget)) ||
        getsockopt(receiver, SOL_SOCKET, SO_RCVBUF, &budget, &length) || length != sizeof(budget) ||
        budget != 65536 || bind(receiver, (struct sockaddr*)&endpoint, sizeof(endpoint))) {
        _exit(79);
    }
    UdpBurst();
    MeasureBatches("udp-burst-16", UdpBurst, 16, 16);
    if (close(sender) || close(receiver)) {
        _exit(80);
    }
}

enum {
    kAdvicePages = 8,
    kAdviceSize  = kAdvicePages * 4096
};

static unsigned char* advised;

static void HintCold(void) {
    if (madvise(advised, kAdviceSize, MADV_COLD) || madvise(advised, kAdviceSize, MADV_NORMAL)) {
        _exit(81);
    }
}

static void RestoreCold(void) {
    if (madvise(advised, kAdviceSize, MADV_PAGEOUT)) {
        _exit(82);
    }
    for (unsigned i = 0; i < kAdvicePages; ++i) {
        volatile unsigned char* page = advised + 4096 * i;
        if (page[0] != i + 1 || page[4095] != 100 - i) {
            _exit(83);
        }
    }
}

/* Each child dirties eight inherited pages, pages them out and restores one
 * half of each pair. Exit must discard the untouched halves independently. */
static void ForkCold(void) {
    int child = fork();
    if (!child) {
        volatile unsigned char* data = advised;
        for (unsigned i = 0; i < kAdvicePages; ++i) {
            data[4096 * i] = (unsigned char)(i + 32);
        }
        if (madvise(advised, kAdviceSize, MADV_PAGEOUT)) {
            _exit(87);
        }
        for (unsigned i = 0; i < kAdvicePages; i += 2) {
            if (data[i * 4096] != i + 32 || data[i * 4096 + 4095] != 100 - i) {
                _exit(88);
            }
        }
        _exit(0);
    }
    int status;
    if (child < 0 || waitpid(child, &status, 0) != child || status) {
        _exit(89);
    }
    for (unsigned i = 0; i < kAdvicePages; ++i) {
        if (advised[i * 4096] != i + 1 || advised[i * 4096 + 4095] != 100 - i) {
            _exit(90);
        }
    }
}

static void MeasurePaging(void) {
    advised = mmap(0, kAdviceSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (advised == MAP_FAILED) {
        _exit(84);
    }
    for (unsigned i = 0; i < kAdvicePages; ++i) {
        advised[i * 4096]        = (unsigned char)(i + 1);
        advised[i * 4096 + 4095] = (unsigned char)(100 - i);
    }
    HintCold();
    MeasureBatches("madvise-cold-8", HintCold, 128, 128);
    if (madvise(advised, kAdviceSize, MADV_PAGEOUT)) {
        _exit(85);
    }
    MeasureSemaphore("semaphore-after-pageout");
    RestoreCold();
    MeasureBatches("pageout-read-8", RestoreCold, 32, 32);
    ForkCold();
    MeasureBatches("fork-pageout-8", ForkCold, 4, 4);
    if (munmap(advised, kAdviceSize)) {
        _exit(86);
    }
}

void MeasureFixedRing(void (*measure)(const char*, void (*)(void), unsigned, unsigned));
void MeasureRing(void (*measure)(const char*, void (*)(void)));

/**
 * @brief Creates, inspects, follows and removes one relative link on the root device.
 */
static void SymbolicLinkCycle(void) {
    /*
     * Both boot images provide a populated bin directory. Check the byte beyond
     * the result as well as the target and the followed directory descriptor.
     */
    char target[4] = {0, 0, 0, '!'};
    if (symlinkat("bin", AT_FDCWD, "/bench-link") ||
        readlinkat(AT_FDCWD, "/bench-link", target, sizeof(target)) != 3 || target[0] != 'b' ||
        target[1] != 'i' || target[2] != 'n' || target[3] != '!') {
        _exit(186);
    }
    const int fd = open("/bench-link", O_RDONLY | O_DIRECTORY);
    if (fd < 0 || close(fd) || unlink("/bench-link")) {
        _exit(187);
    }
}

static int Run(void) {
    if (pipe(requests) || pipe(replies)) {
        return 8;
    }
    Measure("malloc-free-64", SmallBlock);
    Measure("map-touch-unmap", MapPage);
    Measure("pipe-writev-readv", VectorTransfer);
    Measure("descriptor-sched-query", QueryState);
    events                      = epoll_create1(0);
    counter                     = eventfd(0, EFD_NONBLOCK);
    struct epoll_event interest = {.events = EPOLLIN | EPOLLET, .data.fd = counter};
    if (epoll_ctl(events, EPOLL_CTL_ADD, counter, &interest)) {
        return 13;
    }
    Measure("eventfd-epoll", EventRoundTrip);
    close(events);
    close(counter);
    pthread_t worker;
    if (pthread_create(&worker, 0, Echo, 0)) {
        return 9;
    }
    Measure("thread-pipe-roundtrip", RoundTrip);
    if (pthread_join(worker, 0) || close(requests[0]) || close(requests[1]) || close(replies[0]) ||
        close(replies[1])) {
        return 10;
    }
    MeasureLocal("unix-stream", SOCK_STREAM);
    MeasureLocal("unix-dgram", SOCK_DGRAM);
    MeasureLocal("unix-seqpacket", SOCK_SEQPACKET);
    MeasureScheduling(0);
    Measure("guarded-stack", GuardedStack);
    MeasureRing(Measure);
    zeroData[0] = 7;
    ForkBss();
    MeasureBatches("fork-sparse-bss", ForkBss, 16, 16);
    MeasureParallelMapping();
    MeasureScheduling(1);
    MeasureSemaphore("semaphore-roundtrip");
#ifdef MINIOS_NATIVE_POSIX
    imageFd = open("/bin/kernel-bench", O_RDONLY);
#elif defined(MINIOS_COMPARE)
    imageFd = open("/bin/benchmark", O_RDONLY);
#else
    imageFd = open("/proc/self/exe", O_RDONLY);
#endif
    if (imageFd < 0 || read(imageFd, reference, sizeof(reference)) != sizeof(reference) ||
        reference[0] != 0x7f || reference[1] != 'E' || reference[2] != 'L' || reference[3] != 'F') {
        return 58;
    }
    MeasureScheduling(2);
    if (lseek(imageFd, 0, SEEK_CUR) != sizeof(reference) || close(imageFd)) {
        return 59;
    }
    ThreadBurst();
    MeasureBatches("thread-burst-20", ThreadBurst, 2, 2);
    mappedFile = open("/pager-bench", O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (mappedFile < 0 || ftruncate(mappedFile, 32768)) {
        return 69;
    }
    TouchFilePages();
    MeasureBatches("map-file-sparse", TouchFilePages, 64, 64);
    if (close(mappedFile) || unlink("/pager-bench")) {
        return 70;
    }
    ProcessBurst();
    MeasureBatches("process-burst-7", ProcessBurst, 2, 2);
    MeasureUdp();
    MeasurePaging();
    MeasureScheduling(3);
    mappedFile = open("/sync-bench", O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (mappedFile < 0 || ftruncate(mappedFile, 4096)) {
        return 94;
    }
    sharedPage = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, mappedFile, 0);
    if (sharedPage == MAP_FAILED) {
        return 95;
    }
    SyncSharedPage();
    MeasureBatches("msync-shared-page", SyncSharedPage, 64, 64);
    if (munmap(sharedPage, 4096) || close(mappedFile) || unlink("/sync-bench")) {
        return 96;
    }
    MeasureChildLimit();
    CheckMessages();
    struct mq_attr attr = {.mq_maxmsg = 4, .mq_msgsize = 16};
    messages            = mq_open("/mini-bench", O_CREAT | O_EXCL | O_RDWR, 0600, &attr);
    if (messages < 0 || mq_unlink("/mini-bench")) {
        return 104;
    }
    Measure("mq-priority-pair", MessagePair);
    if (mq_close(messages)) {
        return 105;
    }
    bootTimer = timerfd_create(CLOCK_BOOTTIME, 0);
    if (bootTimer < 0) {
        return 106;
    }
    Measure("boottime-expire-read", ExpiredBootTimer);
    if (close(bootTimer)) {
        return 108;
    }
    MeasureSharedCache();
    MeasureLocalRights();

    /*
     * Fixed I/O, completion counter notification and bidirectional page movement.
     */
    MeasureFixedRing(MeasureBatches);
    MeasureTimedQueue(Measure);
    MeasureNetwork(Measure, MeasureBatches);
    MeasureTerminal(MeasureBatches);
    MeasureResources(Measure);
    MeasureResourceUpdates(Measure);
    MeasureIdentity(Measure);
    MeasureDetach(MeasureBatches);
    MeasureSync(MeasureBatches);
    MeasureFork(MeasureBatches);
    MeasureCancel(MeasureBatches);
    MeasurePolicy(MeasureBatches);
#ifdef MINIOS_NATIVE_POSIX
    MeasureExec(MeasureBatches, "/bin/kernel-bench");
#elif defined(MINIOS_COMPARE)
    MeasureExec(MeasureBatches, "/bin/benchmark");
#else
    MeasureExec(MeasureBatches, "/proc/self/exe");
#endif
    MeasureShared(MeasureBatches);
    MeasureResize(MeasureBatches);
    MeasureSignals(MeasureBatches);
    MeasureReadiness(MeasureBatches);
    MeasureBatches("symlink-cycle", SymbolicLinkCycle, 64, 64);
#ifdef MINIOS_NATIVE_POSIX
    MeasureNamedSemaphore(MeasureBatches);
#endif
    return 0;
}

#ifdef MINIOS_NATIVE_POSIX
_Noreturn void _start(int argc, char** argv, char** envp) {
    CheckReplacement(argc, argv, envp);
    _exit(Run());
}
#else
int main(int argc, char** argv, char** envp) {
    CheckReplacement(argc, argv, envp);
    int status = Run();
#ifdef MINIOS_COMPARE
    if (!status) {
        CheckEvents();
    }

    /*
     * The comparison initramfs has no init system to reap PID 1.
     */
    if (getpid() == 1) {
        reboot(RB_POWER_OFF);
    }
#endif
    return status;
}
#endif
