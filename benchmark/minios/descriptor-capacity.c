/**
 * @file descriptor-capacity.c
 * @brief Exercise sparse descriptors, shared open descriptions and frame recovery in MiniOS.
 */

#include "user/include/errno.h"
#include "user/include/semaphore.h"
#include "user/include/stdlib.h"
#include "user/include/signal.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/netinet/in.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/select.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/timerfd.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/sysctl.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/un.h"
#include "user/include/sys/event.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

#define CHECK(expression)   \
    do {                    \
        if (!(expression))  \
            Fail(__LINE__); \
    } while (0)

static void Fail(unsigned line) {
    char message[] = "fd failed 000\n";
    message[10] += line / 100;
    message[11] += line / 10 % 10;
    message[12] += line % 10;
    write(1, message, sizeof(message) - 1);
    _exit(1);
}

enum {
    kLast    = FD_SETSIZE - 1,
    kSets    = 64,
    kSources = 192
};
static struct pollfd      entries[FD_SETSIZE];
static struct epoll_event events[kSources];

/*
 * Exercise all four sparse ranges and close-on-exec on a different page.
 */
static void CheckInheritance(char** environment) {
    int first = eventfd(0, EFD_NONBLOCK);
    CHECK(first == 3 && dup2(first, kLast) == kLast);
    CHECK(fcntl(first, F_DUPFD_CLOEXEC, 700) == 700);
    CHECK(fcntl(first, F_DUPFD, 256) == 256);
    CHECK(fcntl(first, F_DUPFD, 255) == 255);
    CHECK(dup2(first, FD_SETSIZE) == -1 && errno == EBADF);
    CHECK(fcntl(first, F_DUPFD, FD_SETSIZE) == -1 && errno == EINVAL);
    int other = eventfd(7, 0);
    CHECK(other == 4 && dup2(other, kLast) == kLast && !close(other));
    CHECK(dup2(first, kLast) == kLast && !close(first));
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        char* args[] = {"fd-capacity", "child", 0};
        CHECK(fcntl(700, F_GETFD) == FD_CLOEXEC);
        execve("/bin/fd-capacity", args, environment);
        Fail(__LINE__);
    }
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);
    CHECK(fcntl(700, F_GETFD) == FD_CLOEXEC);
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(kLast, &read_set);
    struct timeval timeout = {0, 0};
    CHECK(select(FD_SETSIZE, &read_set, 0, 0, &timeout) == 1 && FD_ISSET(kLast, &read_set));
    for (unsigned i = 0; i < FD_SETSIZE; ++i) {
        entries[i] = (struct pollfd){-1, POLLIN, -1};
    }
    entries[32].fd    = 32;
    entries[512].fd   = 256;
    entries[kLast].fd = kLast;
    CHECK(poll(entries, FD_SETSIZE, 0) == 3);
    for (int i = 0; i < FD_SETSIZE; ++i) {
        CHECK(entries[i].revents == (i == 32 ? POLLNVAL : (i == 512 || i == kLast) ? POLLIN : 0));
    }
    CHECK(poll(entries, FD_SETSIZE + 1, 0) == -1 && errno == EINVAL);
    eventfd_t value;
    CHECK(!eventfd_read(255, &value) && value == 17);
    CHECK(!close(255) && !close(256) && !close(700) && !close(kLast));
}

/*
 * Retire ready watches from both ends of each intrusive list, then reuse the pages.
 */
static void CheckEvents(void) {
    int                sets[kSets], sources[kSources];
    struct epoll_event watch = {.events = EPOLLIN | EPOLLET};
    for (int i = 0; i < kSets; ++i) {
        sets[i] = epoll_create1(0);
        CHECK(sets[i] >= 0);
    }
    for (int i = 0; i < kSources; ++i) {
        sources[i]     = eventfd(0, EFD_NONBLOCK);
        watch.data.u64 = i;
        CHECK(sources[i] >= 0 && !epoll_ctl(sets[0], EPOLL_CTL_ADD, sources[i], &watch));
    }
    for (int i = 1; i < kSets; ++i) {
        CHECK(!epoll_ctl(sets[i], EPOLL_CTL_ADD, sources[0], &watch));
    }
    int udp    = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    int parent = epoll_create1(0);
    CHECK(udp >= 0 && parent >= 0);
    CHECK(!epoll_ctl(sets[0], EPOLL_CTL_ADD, udp, &watch));
    CHECK(!epoll_ctl(parent, EPOLL_CTL_ADD, sets[0], &watch));
    for (int i = 0; i < kSources; ++i) {
        CHECK(!eventfd_write(sources[i], 1));
    }
    CHECK(epoll_wait(parent, events, 1, 0) == 1);
    CHECK(epoll_wait(sets[0], events, kSources, 0) == kSources);
    unsigned char seen[kSources] = {0};
    for (int i = 0; i < kSources; ++i) {
        unsigned id = events[i].data.u64;
        CHECK(id < kSources && !seen[id] && events[i].events == EPOLLIN);
        seen[id] = 1;
    }
    for (int i = 1; i < kSets; i += 2) {
        CHECK(epoll_wait(sets[i], events, 1, 0) == 1 && !close(sets[i]));
    }
    CHECK(!close(sources[0]));
    for (int i = 2; i < kSets; i += 2) {
        CHECK(epoll_wait(sets[i], events, 1, 0) == 0 && !close(sets[i]));
    }
    for (int i = 1; i < kSources; i += 2) {
        CHECK(!epoll_ctl(sets[0], EPOLL_CTL_DEL, sources[i], 0));
    }
    watch.events   = EPOLLOUT | EPOLLET;
    watch.data.u64 = 12345;
    CHECK(!epoll_ctl(sets[0], EPOLL_CTL_MOD, udp, &watch));
    CHECK(epoll_wait(parent, events, 1, 0) == 1);
    CHECK(epoll_wait(sets[0], events, 1, 0) == 1 && events[0].data.u64 == 12345);
    CHECK(!close(sets[0]));
    CHECK(epoll_wait(parent, events, 1, 0) == 0 && !close(parent) && !close(udp));
    for (int i = 1; i < kSources; ++i) {
        CHECK(!close(sources[i]));
    }
    for (int i = 0; i < kSources; ++i) {
        sources[i]             = timerfd_create(CLOCK_MONOTONIC, 0);
        struct itimerspec spec = {
            .it_value = {30 + i % 7, 0}
        };
        CHECK(sources[i] >= 0 && !timerfd_settime(sources[i], 0, &spec, 0));
    }
    for (int i = 0; i < kSources; ++i) {
        CHECK(!close(sources[i * 17 % kSources]));
    }
}

static void CheckFiles(void) {
    int files[80];
    int fd = open("/fd-data", O_CREAT | O_TRUNC | O_RDWR, 0600);
    CHECK(fd == 3 && write(fd, "ok", 2) == 2);
    for (int i = 0; i < 80; ++i) {
        files[i] = open("/fd-data", O_RDONLY);
        CHECK(files[i] >= 0);
    }
    CHECK(!unlink("/fd-data") && !close(fd));
    for (int i = 0; i < 80; ++i) {
        char data;
        CHECK(read(files[i], &data, 1) == 1 && data == 'o' && !close(files[i]));
    }
}

/*
 * Colliding ports must survive arbitrary close order and immediate port reuse.
 */
static void CheckSockets(void) {
    int                sockets[40];
    int                sender  = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_addr = {.s_addr = htonl(INADDR_LOOPBACK)}};
    const struct sockaddr* target = (const struct sockaddr*)&address;
    CHECK(sender >= 0);
    for (int i = 0; i < 40; ++i) {
        address.sin_port = htons(30000 + i * 128);
        sockets[i]       = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        CHECK(sockets[i] >= 0 && !bind(sockets[i], target, sizeof(address)));
        CHECK(sendto(sender, &i, sizeof(i), 0, target, sizeof(address)) == sizeof(i));
    }
    for (int j = 0; j < 40; ++j) {
        int i = j * 13 % 40;
        int value;
        if (i % 2) {
            CHECK(read(sockets[i], &value, sizeof(value)) == sizeof(value) && value == i);
        }
        int alias = dup(sockets[i]);
        CHECK(alias >= 0 && !close(sockets[i]));
        int next         = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        address.sin_port = htons(30000 + i * 128);
        CHECK(bind(next, target, sizeof(address)) == -1 && errno == EADDRINUSE);
        CHECK(!close(alias) && !bind(next, target, sizeof(address)));
        CHECK(read(next, &value, sizeof(value)) == -1 && errno == EAGAIN && !close(next));
    }
    CHECK(!close(sender));
}

static int ReceiveBudget(int fd) {
    int       value  = -1;
    socklen_t length = sizeof(value);
    CHECK(!getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &value, &length) && length == sizeof(value));
    return value;
}

/*
 * Check shared socket budgets, global defaults, FIFO preservation and closing an unread queue.
 */
static void CheckReceiveBudgets(void) {
    const char* initial = "net.core.rmem_default";
    const char* maximum = "net.core.rmem_max";
    size_t      size    = 0;
    int         old, limit, value = 16384;
    CHECK(!sysctlbyname(initial, 0, &size, 0, 0) && size == sizeof(old));
    CHECK(sysctlbyname("net.core.rmem", 0, &size, 0, 0) == -1 && errno == ENOENT);
    int sender = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(sender >= 0 && ReceiveBudget(sender) == 8192);
    size = 1;
    CHECK(sysctlbyname(initial, &old, &size, &value, sizeof(value)) == -1 && errno == ENOMEM);
    CHECK(size == sizeof(old));
    CHECK(!sysctlbyname(initial, &old, &size, &value, sizeof(value)) && old == 8192);
    CHECK(ReceiveBudget(sender) == old);
    CHECK(sysctlbyname(maximum, 0, 0, &old, sizeof(old)) == -1 && errno == EINVAL);
    value = 32768;
    CHECK(!sysctlbyname(maximum, &limit, &size, &value, sizeof(value)));
    int child = fork();
    if (!child) {
        int fd = socket(AF_INET6, SOCK_DGRAM, 0);
        _exit(fd < 0 || ReceiveBudget(fd) != 16384 || close(fd));
    }
    int status;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && !status);
    int fd    = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    int alias = dup(fd);
    CHECK(fd >= 0 && alias >= 0 && ReceiveBudget(fd) == 16384);
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port   = htons(31821),
        .sin_addr   = {.s_addr = htonl(INADDR_LOOPBACK)}};
    const struct sockaddr* target = (const struct sockaddr*)&address;
    CHECK(!bind(fd, target, sizeof(address)));
    value = 0x7fffffff;
    CHECK(!setsockopt(alias, SOL_SOCKET, SO_RCVBUF, &value, sizeof(value)));
    CHECK(ReceiveBudget(fd) == 65536);
    CHECK(setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &old, 1) == -1 && errno == EINVAL);
    CHECK(setsockopt(fd, SOL_SOCKET, SO_RCVBUF, 0, sizeof(old)) == -1 && errno == EFAULT);
    CHECK(ReceiveBudget(fd) == 65536);
    for (int i = 0; i < 33; ++i) {
        CHECK(sendto(sender, &i, sizeof(i), 0, target, sizeof(address)) == sizeof(i));
    }
    value = 0;
    CHECK(!setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &value, sizeof(value)));
    CHECK(ReceiveBudget(alias) == 2048 && !close(fd));
    CHECK(sendto(sender, "x", 1, 0, target, sizeof(address)) == 1);
    for (int i = 0; i < 32; ++i) {
        CHECK(read(alias, &value, sizeof(value)) == sizeof(value) && value == i);
    }
    CHECK(read(alias, &value, sizeof(value)) == -1 && errno == EAGAIN);
    CHECK(sendto(sender, "", 0, 0, target, sizeof(address)) == 0);
    CHECK(sendto(sender, "x", 1, 0, target, sizeof(address)) == 1);
    CHECK(read(alias, &value, sizeof(value)) == 0);
    CHECK(read(alias, &value, sizeof(value)) == -1 && errno == EAGAIN);
    CHECK(sendto(sender, "x", 1, 0, target, sizeof(address)) == 1);
    CHECK(!close(alias) && !close(sender));
    CHECK(!sysctlbyname(initial, 0, 0, &old, sizeof(old)));
    CHECK(!sysctlbyname(maximum, 0, 0, &limit, sizeof(limit)));
}

static void CheckIpv6(void) {
    int ipv4   = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    int server = socket(AF_INET6, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    int client = socket(AF_INET6, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    CHECK(ipv4 >= 0 && server >= 0 && client >= 0);
    struct sockaddr_in  local  = {.sin_family = AF_INET, .sin_port = htons(31501)};
    struct sockaddr_in6 target = {
        .sin6_family = AF_INET6, .sin6_port = htons(31501), .sin6_addr = IN6ADDR_LOOPBACK_INIT};
    CHECK(!bind(ipv4, (const struct sockaddr*)&local, sizeof(local)));
    CHECK(!bind(server, (const struct sockaddr*)&target, sizeof(target)));
    struct sockaddr_in6 source = {0};
    socklen_t           length = sizeof(source);
    CHECK(!getsockname(server, (struct sockaddr*)&source, &length));
    CHECK(length == 28 && source.sin6_family == AF_INET6 && source.sin6_addr.s6_addr[15] == 1);
    CHECK(sendto(client, "ip6", 3, 0, (const struct sockaddr*)&target, sizeof(target)) == 3);
    char data[4];
    CHECK(read(ipv4, data, 4) == -1 && errno == EAGAIN);
    CHECK(recvfrom(server, data, 4, 0, (struct sockaddr*)&source, &length) == 3);
    CHECK(length == 28 && source.sin6_port != 0 && data[2] == '6');
    CHECK(sendto(server, data, 3, 0, (const struct sockaddr*)&source, length) == 3);
    CHECK(read(client, data, 4) == 3 && data[2] == '6');
    target.sin6_addr.s6_addr[0] = 0x20;
    CHECK(
        sendto(client, data, 3, 0, (const struct sockaddr*)&target, sizeof(target)) == -1 &&
        errno == ENETUNREACH);
    CHECK(!close(client) && !close(server) && !close(ipv4));
}

static void CheckLimit(void) {
    for (int fd = 3; fd <= kLast; ++fd) {
        CHECK(eventfd(0, 0) == fd);
    }
    CHECK(eventfd(0, 0) == -1 && errno == EMFILE);
    CHECK(epoll_create1(0) == -1 && errno == EMFILE);
    CHECK(open("/fd-data", O_CREAT | O_RDWR, 0600) == -1 && errno == EMFILE);
    CHECK(!close(511));
    int ends[2];
    CHECK(pipe(ends) == -1 && errno == EMFILE);
    CHECK(dup(3) == 511);
    for (int fd = kLast; fd >= 3; --fd) {
        CHECK(!close(fd));
    }
    CHECK(open("/fd-data", O_RDONLY) == -1 && errno == ENOENT);
}

/*
 * Reach real frame exhaustion on small boots, and demand identical capacity on retry.
 */
static void CheckPipes(void) {
    int ends[160][2];
    int previous = 0;
    for (int round = 0; round < 3; ++round) {
        int count = 0;
        while (count < 160 && !pipe(ends[count])) {
            CHECK(write(ends[count][1], "p", 1) == 1);
            ++count;
        }
        CHECK(count > 8 && (count == 160 || errno == ENOMEM));
        CHECK(!round || count == previous);
        previous = count;
        while (count) {
            char byte;
            int* pair = ends[--count];
            CHECK(!close(pair[1]) && read(pair[0], &byte, 1) == 1 && byte == 'p');
            CHECK(read(pair[0], &byte, 1) == 0 && !close(pair[0]));
        }
    }
}

/*
 * Cover full ring ownership transfer, wrapped prefixes, tee, readiness and EOF.
 */
static void CheckStreamSplice(void) {
    int stream[2], relay[2];
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, stream) && !pipe(relay));
    static unsigned char payload[8192], restored[8192];
    for (int i = 0; i < 8192; ++i) {
        payload[i] = (unsigned char)(i * 37 + i / 4096);
    }
    CHECK(splice(stream[1], 0, relay[1], 0, 4, SPLICE_F_NONBLOCK) == -1 && errno == EAGAIN);
    CHECK(write(relay[1], payload, 8192) == 8192);
    CHECK(splice(relay[0], 0, stream[0], 0, 8192, SPLICE_F_MOVE) == 8192);
    CHECK(splice(stream[1], 0, relay[1], 0, 8192, SPLICE_F_MOVE) == 8192);
    CHECK(read(relay[0], restored, 8192) == 8192);
    for (int i = 0; i < 8192; ++i) {
        CHECK(payload[i] == restored[i]);
    }
    CHECK(write(stream[0], "s", 1) == 1 && write(relay[1], payload, 4097) == 4097);
    CHECK(splice(relay[0], 0, stream[0], 0, 4097, 0) == 4097);
    CHECK(splice(stream[1], 0, relay[1], 0, 4098, 0) == 4098);
    CHECK(read(relay[0], restored, 4098) == 4098 && restored[0] == 's');
    for (int i = 0; i < 4097; ++i) {
        CHECK(payload[i] == restored[i + 1]);
    }
    CHECK(!close(stream[0]) && splice(stream[1], 0, relay[1], 0, 4, 0) == 0);
    CHECK(!close(stream[1]) && !close(relay[0]) && !close(relay[1]));
}

static void CheckSplice(void) {
    CheckStreamSplice();
    static unsigned char payload[4096], result[4096];
    int                  a[2], b[2];
    CHECK(!pipe(a) && !pipe(b));
    for (int i = 0; i < 4096; ++i) {
        payload[i] = (unsigned char)(i ^ (i >> 8));
    }
    CHECK(splice(a[0], 0, b[1], 0, 1, SPLICE_F_NONBLOCK) == -1 && errno == EAGAIN);
    CHECK(tee(a[0], a[1], 1, 0) == -1 && errno == EINVAL);
    off_t offset = 0;
    CHECK(splice(a[0], &offset, b[1], 0, 1, 0) == -1 && errno == ESPIPE);
    CHECK(write(a[1], payload, 4096) == 4096 && read(a[0], result, 4093) == 4093);
    CHECK(write(a[1], payload, 4093) == 4093);
    CHECK(tee(a[0], b[1], 8, 0) == 8 && read(b[0], result, 8) == 8);
    CHECK(result[2] == payload[4095] && result[3] == payload[0]);
    CHECK(splice(a[0], 0, b[1], 0, 4096, SPLICE_F_MOVE) == 4096);
    CHECK(read(b[0], result, 4096) == 4096);
    for (int i = 0; i < 4096; ++i) {
        CHECK(result[i] == payload[(i + 4093) % 4096]);
    }
    int                set   = epoll_create1(0);
    struct epoll_event watch = {.events = EPOLLIN | EPOLLET};
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, b[0], &watch));
    CHECK(write(a[1], "test", 4) == 4 && splice(a[0], 0, b[1], 0, 2, 0) == 2);
    CHECK(epoll_wait(set, events, 1, 0) == 1);
    CHECK(splice(a[0], 0, b[1], 0, 4, 0) == 2 && read(b[0], result, 4) == 4);
    CHECK(result[0] == 't' && result[1] == 'e' && result[2] == 's' && result[3] == 't');
    CHECK(!close(a[1]) && splice(a[0], 0, b[1], 0, 1, 0) == 0);
    CHECK(!close(set) && !close(a[0]) && !close(b[0]) && !close(b[1]));
}

/*
 * A virtual span larger than boot RAM must only allocate private pages on write.
 */
static void CheckMappings(void) {
    enum {
        span = 32 * 1024 * 1024
    };

    unsigned char* shared =
        mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    unsigned char* lazy =
        mmap(0, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    CHECK(shared != MAP_FAILED && lazy != MAP_FAILED);
    for (int page = 0; page < span; page += 4096) {
        CHECK(lazy[page] == 0);
    }
    sem_t* gate = (sem_t*)(shared + 128);
    CHECK(!sem_init(gate, 1, 0) && !sem_init(gate + 1, 1, 0));
    shared[0] = 19;
    lazy[0]   = 37;
    int pipes[2];
    CHECK(!pipe(pipes));
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        CHECK(!sem_wait(gate));
        CHECK(shared[0] == 19 && lazy[0] == 37);
        shared[0]      = 42;
        lazy[0]        = 10;
        lazy[span - 1] = 77;
        CHECK(write(pipes[1], "hi", 2) == 2);
        CHECK(read(pipes[0], shared + 4095, 2) == 2);
        CHECK(!sem_post(gate + 1));
        CHECK(!munmap(shared, 8192) && !munmap(lazy, span));
        _exit(0);
    }
    const struct timespec delay = {0, 3000000};
    CHECK(!nanosleep(&delay, 0));
    CHECK(!sem_post(gate) && !sem_wait(gate + 1));
    CHECK(!sem_destroy(gate) && !sem_destroy(gate + 1));
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);
    CHECK(shared[0] == 42 && shared[4095] == 'h' && shared[4096] == 'i');
    CHECK(lazy[0] == 37 && !lazy[4096] && !lazy[span - 1]);
    CHECK(write(pipes[1], "ok", 2) == 2 && read(pipes[0], lazy + 8191, 2) == 2);
    CHECK(lazy[8191] == 'o' && lazy[8192] == 'k' && !lazy[12288]);
    CHECK(!close(pipes[0]) && !close(pipes[1]));
    CHECK(!munmap(shared, 8192) && !munmap(lazy, span));
}

void StartPressureRing(void);
void CheckPressureRing(int fd, int expected);

/*
 * Force partial descriptor inheritance, then verify that no frame or alias leaked.
 */
static int CheckPressure(void) {
    static void* pages[512];
    int          count = 0;
    int          channels[2];
    StartPressureRing();
    int                udp     = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port   = htons(31822),
        .sin_addr   = {.s_addr = htonl(INADDR_LOOPBACK)}};
    const struct sockaddr* target = (const struct sockaddr*)&address;
    CHECK(udp >= 0 && !bind(udp, target, sizeof(address)));
    CHECK(sendto(udp, "a", 1, 0, target, sizeof(address)) == 1);
    CHECK(sendto(udp, "b", 1, 0, target, sizeof(address)) == 1);
    CHECK(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, channels));
    CHECK(dup2(1, 314) == 314 && dup2(1, 701) == 701);
    while (count < 512) {
        void* page = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        pages[count++] = page;
    }
    CHECK(count > 1 && count < 512 && errno == ENOMEM);

    /*
     * The next packet needs a fresh slab. UDP drops only the new arrival.
     */
    CHECK(sendto(udp, "c", 1, 0, target, sizeof(address)) == 1);
    CHECK(dup2(1, kLast) == -1 && errno == ENOMEM);
    CHECK(dup2(2, 314) == 314);
    char small[128] = "hot";
    CHECK(write(channels[0], small, 3) == 3);
    CHECK(write(channels[0], small, sizeof(small)) == -1 && errno == ENOMEM);
    CHECK(read(channels[1], small, 3) == 3 && small[2] == 't');
    CHECK(epoll_create1(0) == -1 && errno == ENOMEM);
    CHECK(eventfd(0, 0) == -1 && errno == ENOMEM);
    CheckPressureRing(channels[1], -ENOMEM);
    CHECK(!munmap(pages[--count], 4096));
    CheckPressureRing(channels[1], -ENOMEM);
    for (int i = 0; i < 3; ++i) {
        CHECK(fork() == -1 && errno == ENOMEM);
        CHECK(dup2(1, kLast) == kLast && !close(kLast));
    }
    CHECK(!close(314) && !close(701));

    for (int i = 0; i < count; ++i) {
        CHECK(!munmap(pages[i], 4096));
    }
    char byte;
    CHECK(read(udp, &byte, 1) == 1 && byte == 'a');
    CHECK(read(udp, &byte, 1) == 1 && byte == 'b');
    CHECK(read(udp, &byte, 1) == -1 && errno == EAGAIN);
    CHECK(sendto(udp, "d", 1, 0, target, sizeof(address)) == 1);
    CHECK(read(udp, &byte, 1) == 1 && byte == 'd' && !close(udp));
    CheckPressureRing(channels[1], 0);
    CHECK(!close(channels[0]) && !close(channels[1]));
    return count;
}

/*
 * Cover both independent handle growth and the old fixed transport limits.
 */
static void CheckDynamicDevices(void) {
    int                listeners[64], masters[16];
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
    for (int i = 0; i < 64; ++i) {
        listeners[i]     = socket(AF_INET, SOCK_STREAM, 0);
        address.sin_port = htons(21000 + i);
        CHECK(listeners[i] >= 0 && !bind(listeners[i], (void*)&address, sizeof(address)));
        CHECK(!listen(listeners[i], 64));
    }
    for (int i = 0; i < 16; ++i) {
        masters[i] = posix_openpt(O_RDWR | O_NOCTTY);
        CHECK(masters[i] >= 0 && !unlockpt(masters[i]));
    }
    char name[32], byte;
    CHECK(!ptsname_r(masters[15], name, sizeof(name)) && name[9] == '1' && name[10] == '5');
    int slave = open(name, O_RDWR | O_NOCTTY);
    CHECK(slave >= 0 && write(slave, "Q", 1) == 1);
    CHECK(read(masters[15], &byte, 1) == 1 && byte == 'Q');
    CHECK(!close(masters[15]) && !close(slave));
    CHECK(open(name, O_RDWR | O_NOCTTY) == -1 && errno == ENOENT);
    CHECK(open("/dev/pts/4294967296", O_RDWR) == -1 && errno == ENOENT);
    for (int i = 0; i < 15; ++i) {
        CHECK(!close(masters[i]));
    }
    for (int i = 0; i < 64; ++i) {
        CHECK(!close(listeners[i]));
    }
}

/*
 * A sparse highest descriptor must not consume one million slots of physical storage.
 */
static void CheckSparseLimits(void) {
    enum {
        top   = 1048575,
        batch = 4097
    };
    struct rlimit initial, old;
    CHECK(!getrlimit(RLIMIT_NOFILE, &initial));
    CHECK(initial.rlim_cur == 1024 && initial.rlim_max == top + 1);
    struct rlimit raised = {top + 1, top + 1};
    CHECK(!prlimit(getpid(), RLIMIT_NOFILE, &raised, &old) && old.rlim_cur == 1024);
    int source = eventfd(0, 0), ep = epoll_create1(0), kq = kqueue();
    CHECK(source == 3 && ep == 4 && kq == 5);
    CHECK(dup2(source, top) == top && dup2(source, top + 1) == -1 && errno == EBADF);
    CHECK(fcntl(source, F_DUPFD, top) == -1 && errno == EMFILE);
    CHECK(fcntl(source, F_DUPFD, 8192) == 8192);
    CHECK(dup2(source, 8193) == 8193 && !close(8192));
    CHECK(!eventfd_write(8193, 1));
    struct epoll_event watch = {.events = EPOLLIN}, result;
    CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, top, &watch));
    struct kevent change, out;
    EV_SET(&change, top, EVFILT_READ, EV_ADD, 0, 0, 0);
    struct timespec now = {0};
    CHECK(kevent(kq, &change, 1, &out, 1, &now) == 1 && out.ident == top);
    CHECK(epoll_wait(ep, &result, 1, 0) == 1);
    static struct pollfd many[batch];
    for (int i = 0; i < batch; i++) {
        many[i] = (struct pollfd){-1, POLLIN, 99};
    }
    many[batch - 1].fd = top;
    CHECK(poll(many, batch, 0) == 1 && many[batch - 1].revents == POLLIN && !many[1024].revents);
    CHECK(!close_range(8193, top, CLOSE_RANGE_CLOEXEC));
    CHECK(fcntl(top, F_GETFD) == FD_CLOEXEC);
    CHECK(!setrlimit(RLIMIT_NOFILE, &initial));
    CHECK(poll(many, batch, 0) == -1 && errno == EINVAL);
    CHECK(poll(&many[batch - 1], 1, 0) == 1);
    int child = fork();
    CHECK(child >= 0);
    if (!child) {
        struct rlimit small = {6, 6}, bad = {7, 6};
        CHECK(!getrlimit(RLIMIT_NOFILE, &old) && old.rlim_cur == initial.rlim_cur);
        CHECK(setrlimit(RLIMIT_NOFILE, &bad) == -1 && errno == EINVAL);
        CHECK(!setrlimit(RLIMIT_NOFILE, &small));
        CHECK(setrlimit(RLIMIT_NOFILE, &initial) == -1 && errno == EPERM);
        CHECK(dup(source) == -1 && errno == EMFILE && !eventfd_write(top, 1));
        CHECK(!close_range(6, UINT32_MAX, 0) && fcntl(top, F_GETFD) == -1 && errno == EBADF);
        _exit(0);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child && !status);
    eventfd_t value;
    CHECK(!eventfd_read(top, &value) && value == 2);
    CHECK(!close_range(3, UINT32_MAX, 0));
    CHECK(!setrlimit(RLIMIT_NOFILE, &raised));
    for (int i = 3; i < 4097; ++i) {
        CHECK(dup(1) == i);
    }
    CHECK(!close_range(1024, 4095, 0) && dup(1) == 1024);
    CHECK(!close_range(3, UINT32_MAX, 0));
    CHECK(!setrlimit(RLIMIT_NOFILE, &initial));
}

static void FileBusError(int number) {
    _exit(number == SIGBUS ? 73 : 74);
}

/*
 * Truncating a resident page revokes every alias, including the parent's after fork.
 */
static void CheckFileFaults(int pressure) {
    int fd = open("/fault-map", O_RDWR | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0 && !ftruncate(fd, 16384));
    CHECK(pwrite(fd, "q", 1, 8192) == 1);
    unsigned char* view = mmap(0, 16384, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(view != MAP_FAILED);
    const int freeBefore = pressure ? CheckPressure() : 0;
    CHECK(!msync(view, 16384, MS_ASYNC));
    CHECK(!pressure || CheckPressure() == freeBefore);
    CHECK(!mprotect(view + 8192, 4096, PROT_READ));
    int   status;
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        CHECK(signal(SIGSEGV, FileBusError) != SIG_ERR && signal(SIGBUS, FileBusError) != SIG_ERR);
        ((volatile unsigned char*)view)[8192] = 0;
        _exit(1);
    }
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 74);
    CHECK(((volatile unsigned char*)view)[8192] == 'q');
    CHECK(!pressure || CheckPressure() < freeBefore);
    CHECK(!mprotect(view + 8192, 4096, PROT_READ | PROT_WRITE));
    view[8192] = 'w';

    /*
     * The destination has never been touched by user code.
     */
    CHECK(pread(fd, view, 1, 8192) == 1 && view[0] == 'w');
    CHECK(!munmap(view + 4096, 4096));
    unsigned char* replacement =
        mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(replacement == view + 4096);
    replacement[0] = 'r';

    child = fork();
    CHECK(child >= 0);
    if (!child) {
        CHECK(view[8192] == 'w' && !ftruncate(fd, 4096));
        CHECK(signal(SIGBUS, FileBusError) != SIG_ERR);
        _exit(((volatile unsigned char*)view)[8192]);
    }
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 73);
    CHECK(pwrite(fd, view + 8192, 1, 0) == -1 && errno == EFAULT);
    CHECK(replacement[0] == 'r' && view[0] == 'w');
    CHECK(!ftruncate(fd, 16384));
    CHECK(((volatile unsigned char*)view)[8192] == 0);
    CHECK(pwrite(fd, "x", 1, 12288) == 1 && !close(fd) && !unlink("/fault-map"));

    /*
     * An unpopulated reservation keeps its inode even after unlink and fd removal.
     */
    CHECK(((volatile unsigned char*)view)[12288] == 'x');
    CHECK(!munmap(view, 16384));
}

/*
 * Test resident and faulting copies, holes, packed-file moves and EOF clipping.
 */
static void CheckSharedSync(void) {
    const int prefix = open("/prefix", O_CREAT | O_RDWR | O_TRUNC, 0600);
    CHECK(prefix >= 0 && !ftruncate(prefix, 3));
    const int fd = open("/shared-sync", O_CREAT | O_RDWR | O_TRUNC, 0600);
    CHECK(fd >= 0 && !ftruncate(fd, 8195));
    unsigned char* page = mmap(0, 12288, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(page != MAP_FAILED);
    page[0]    = 1;
    page[4095] = 2;
    page[4096] = 3;
    page[8194] = 4;
    page[8195] = 5;
    CHECK(!msync(page, 8195, MS_SYNC));
    CHECK(msync(page, 1, MS_ASYNC | MS_SYNC) == -1 && errno == EINVAL);
    CHECK(msync(page, 1, 8) == -1 && errno == EINVAL);
    CHECK(pread(fd, (void*)1, 1, 0) == -1 && errno == EFAULT);
    unsigned char data[4] = {0};
    CHECK(pread(fd, data, 2, 4095) == 2 && data[0] == 2 && data[1] == 3);
    CHECK(pread(fd, data, 4, 8194) == 1 && data[0] == 4);
    page[0] = 6;
    CHECK(!ftruncate(prefix, 35) && !msync(page, 4096, MS_SYNC));
    CHECK(pread(fd, data, 1, 0) == 1 && data[0] == 6);
    CHECK(!munmap(page + 4096, 4096));
    CHECK(msync(page, 12288, MS_SYNC) == -1 && errno == ENOMEM);
    CHECK(!munmap(page, 4096) && !munmap(page + 8192, 4096));
    CHECK(!ftruncate(fd, 8196) && pread(fd, data, 2, 8194) == 2 && data[0] == 4 && !data[1]);
    CHECK(pread(fd, data, 1, 0) == 1 && data[0] == 6);
    CHECK(!close(fd) && !close(prefix) && !unlink("/prefix") && !unlink("/shared-sync"));
}

/*
 * Independent descriptions, fork, truncation, private snapshots and unlink all share one inode.
 */
static void CheckFileCache(void) {
    int fd = open("/mapped", O_CREAT | O_RDWR | O_TRUNC, 0600);
    CHECK(fd >= 0 && !ftruncate(fd, 8192));
    int other    = open("/mapped", O_RDWR);
    int readOnly = open("/mapped", O_RDONLY);
    CHECK(other >= 0 && readOnly >= 0);
    CHECK(
        mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, readOnly, 0) == MAP_FAILED &&
        errno == EACCES);
    unsigned char* a = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    unsigned char* b = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, other, 4096);
    unsigned char* c = mmap(0, 4096, PROT_READ, MAP_SHARED, readOnly, 4096);
    CHECK(a != MAP_FAILED && b != MAP_FAILED && c != MAP_FAILED);
    CHECK(mprotect(c, 4096, PROT_READ | PROT_WRITE) == -1);
    a[4096] = 57;
    unsigned char data;
    CHECK(b[0] == 57 && c[0] == 57 && pread(other, &data, 1, 4096) == 1 && data == 57);
    CHECK(pwrite(fd, "ab", 2, 4095) == 2 && b[0] == 'b' && c[0] == 'b' && a[4095] == 'a');
    unsigned char* privatePage = mmap(0, 4096, PROT_READ, MAP_PRIVATE, fd, 4096);
    CHECK(privatePage != MAP_FAILED && !close(readOnly) && !close(other));
    int child = fork();
    CHECK(child >= 0);
    if (!child) {
        b[0] = 42;
        CHECK(!msync(a, 8192, MS_SYNC));
        _exit(0);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child && !status);
    CHECK(c[0] == 42 && a[4096] == 42 && privatePage[0] == 'b');
    CHECK(msync(a + 1, 1, MS_SYNC) == -1 && errno == EINVAL);
    CHECK(!munmap(privatePage, 4096) && !munmap(c, 4096) && !munmap(b, 4096));
    CHECK(!close(fd) && !munmap(a, 4096));
    a[4096] = 98;
    CHECK(!munmap(a + 4096, 4096));
    fd = open("/mapped", O_RDWR);
    CHECK(fd >= 0 && pread(fd, &data, 1, 4096) == 1 && data == 98);
    a = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 4096);
    CHECK(a != MAP_FAILED && !unlink("/mapped") && !close(fd));
    fd = open("/mapped", O_RDWR | O_CREAT | O_EXCL, 0600);
    CHECK(fd >= 0 && write(fd, "v", 1) == 1 && a[0] == 98);
    CHECK(!munmap(a, 4096) && !close(fd) && !unlink("/mapped"));
}

/*
 * Resize a wrapped pipe through an alias without dropping data or weakening atomic writes.
 */
static void CheckPipeResize(void) {
    int fds[2], dst[2];
    CHECK(!pipe2(fds, O_NONBLOCK) && !pipe(dst));
    int alias = dup(fds[1]);
    CHECK(alias >= 0 && fcntl(alias, F_GETPIPE_SZ) == 65536);
    CHECK(fcntl(fds[0], F_SETPIPE_SZ, 4097) == 8192 && fcntl(alias, F_GETPIPE_SZ) == 8192);
    CHECK(fcntl(alias, F_SETPIPE_SZ, 1048577) == -1 && errno == EPERM);
    static unsigned char payload[12288], data[8192];
    for (unsigned i = 0; i < sizeof(payload); i++) {
        payload[i] = (i * 3) ^ (i >> 8);
    }
    CHECK(write(alias, payload, 8192) == 8192);
    CHECK(read(fds[0], data, 3000) == 3000);
    CHECK(write(alias, payload + 8192, 4096) == -1 && errno == EAGAIN);
    CHECK(write(alias, payload + 8192, 3000) == 3000);
    CHECK(fcntl(fds[0], F_SETPIPE_SZ, 1) == -1 && errno == EBUSY);
    CHECK(fcntl(alias, F_SETPIPE_SZ, 1048576) == 1048576);
    CHECK(splice(fds[0], 0, dst[1], 0, 8192, SPLICE_F_MOVE) == 8192);
    CHECK(read(dst[0], data, 8192) == 8192);
    for (unsigned i = 0; i < 8192; i++) {
        CHECK(data[i] == payload[3000 + i]);
    }
    CHECK(fcntl(fds[1], F_SETPIPE_SZ, 0) == 4096);
    CHECK(!close(fds[0]) && !close(fds[1]) && !close(alias) && !close(dst[0]) && !close(dst[1]));
}

/*
 * Lowered ceilings affect future allocations and propagate into forked processes.
 */
static void CheckResourceLimits(void) {
    struct rlimit old, ceiling = {64 * 1024 * 1024, RLIM_INFINITY};
    CHECK(!prlimit(0, RLIMIT_AS, &ceiling, &old) && old.rlim_cur == RLIM_INFINITY);
    const int flags  = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
    const int prot   = PROT_READ | PROT_WRITE;
    size_t    length = 32 * 1024 * 1024;
    for (int i = 0; i < 2; ++i) {
        char* mapping = mmap(0, length, prot, flags, -1, 0);
        CHECK(mapping != MAP_FAILED);
        CHECK(mmap(0, length, prot, flags, -1, 0) == MAP_FAILED && errno == ENOMEM);
        CHECK(!munmap(mapping, length) && !munmap(mapping, length));
    }
    CHECK(!setrlimit(RLIMIT_AS, &old));
    int fd = open("/limited", O_CREAT | O_RDWR | O_TRUNC, 0600);
    CHECK(fd >= 0 && signal(SIGXFSZ, SIG_IGN) != SIG_ERR);
    ceiling.rlim_cur = 3;
    CHECK(!prlimit(0, RLIMIT_FSIZE, &ceiling, &old));
    CHECK(write(fd, "abcdef", 6) == 3 && write(fd, "d", 1) == -1 && errno == EFBIG);
    CHECK(ftruncate(fd, 4) == -1 && errno == EFBIG);
    CHECK(!setrlimit(RLIMIT_FSIZE, &old) && !ftruncate(fd, 4));

    /*
     * Remote limits must affect the target's allocator and file writes, while
     * copying old values into the caller's private stack after fork.
     */
    int gate[2];
    CHECK(!pipe(gate));
    const pid_t target = fork();
    CHECK(target >= 0);
    if (!target) {
        char byte;
        CHECK(!close(gate[1]) && read(gate[0], &byte, 1) == 0);
        CHECK(mmap(0, 4096, prot, flags, -1, 0) == MAP_FAILED && errno == ENOMEM);
        CHECK(pwrite(fd, "x", 1, 3) == -1 && errno == EFBIG);
        _exit(0);
    }
    struct rlimit address = {4096, RLIM_INFINITY};
    CHECK(!prlimit(target, RLIMIT_AS, &address, &old) && old.rlim_cur == RLIM_INFINITY);
    CHECK(!prlimit(target, RLIMIT_FSIZE, &ceiling, &old) && old.rlim_cur == RLIM_INFINITY);
    CHECK(!getrlimit(RLIMIT_AS, &old) && old.rlim_cur == RLIM_INFINITY);
    CHECK(!getrlimit(RLIMIT_FSIZE, &old) && old.rlim_cur == RLIM_INFINITY);
    CHECK(!close(gate[0]) && !close(gate[1]));
    int childStatus;
    CHECK(waitpid(target, &childStatus, 0) == target && !childStatus);
    CHECK(signal(SIGXFSZ, SIG_DFL) != SIG_ERR);
    int pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        CHECK(!setrlimit(RLIMIT_FSIZE, &ceiling));
        write(fd, "d", 1);
        _exit(1);
    }
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGXFSZ);
    CHECK(!close(fd) && !unlink("/limited"));
}

/*
 * Exercise all four metadata frames and verify rollback at a bad final range.
 */
static void CheckLargeVectors(void) {
    int ends[2];
    CHECK(sysconf(_SC_IOV_MAX) == 1024 && sysconf(_SC_PAGESIZE) == 4096);
    CHECK(!pipe2(ends, O_NONBLOCK));
    struct iovec* ranges = calloc(IOV_MAX, sizeof(*ranges));
    CHECK(ranges);
    char source[IOV_MAX], dest[IOV_MAX];
    for (int i = 0; i < IOV_MAX; ++i) {
        source[i] = i % 103;
        ranges[i] = (struct iovec){source + i, 1};
    }
    CHECK(writev(ends[1], ranges, IOV_MAX) == IOV_MAX);
    for (int i = 0; i < IOV_MAX; ++i) {
        ranges[i].iov_base = dest + i;
    }
    ranges[IOV_MAX - 1].iov_base = 0;
    CHECK(readv(ends[0], ranges, IOV_MAX) == -1 && errno == EFAULT);
    ranges[IOV_MAX - 1].iov_base = dest + IOV_MAX - 1;
    CHECK(readv(ends[0], ranges, IOV_MAX) == IOV_MAX);
    for (int i = 0; i < IOV_MAX; ++i) {
        CHECK(dest[i] == source[i]);
    }
    free(ranges);
    CHECK(!close(ends[0]) && !close(ends[1]));
}

void CheckRings(int large);

/*
 * Backlog pressure, copy faults and receiver exhaustion must not leak aliases.
 */
static void CheckLocalRollback(void) {
    struct sockaddr_un name     = {.sun_family = AF_UNIX, .sun_path = "/queue.sock"};
    struct sockaddr*   path     = (struct sockaddr*)&name;
    int                listener = socket(AF_UNIX, SOCK_STREAM, 0);
    int                first    = socket(AF_UNIX, SOCK_STREAM, 0);
    int                second   = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CHECK(first >= 0 && second >= 0 && listener >= 0);
    CHECK(!bind(listener, path, sizeof(name)) && !listen(listener, 0));
    CHECK(!connect(first, path, sizeof(name)));
    CHECK(connect(second, path, sizeof(name)) == -1 && errno == EAGAIN);
    socklen_t length = sizeof(name);
    CHECK(accept(listener, (struct sockaddr*)1, &length) == -1 && errno == EFAULT);
    int peer = accept(listener, 0, 0);
    CHECK(peer >= 0 && !connect(second, path, sizeof(name)));
    CHECK(!close(listener) && !unlink(name.sun_path));
    char byte = 'a';
    CHECK(!read(second, &byte, 1) && !close(second));

    int channel[2];
    CHECK(!pipe(channel));

    union {
        /**
         * @brief Alignment required for the ancillary header.
         */
        struct cmsghdr header;

        /**
         * @brief Control storage for one descriptor at the capacity boundary.
         */
        unsigned char buffer[CMSG_SPACE(sizeof(int))];
    } control             = {0};
    struct iovec  vector  = {&byte, 1};
    struct msghdr message = {
        .msg_iov        = &vector,
        .msg_iovlen     = 1,
        .msg_control    = control.buffer,
        .msg_controllen = sizeof(control)};
    control.header.cmsg_type  = SCM_RIGHTS;
    control.header.cmsg_level = SOL_SOCKET;
    control.header.cmsg_len   = sizeof(control) + 1;
    CHECK(sendmsg(first, &message, 0) == -1 && errno == EINVAL);
    control.header.cmsg_len = CMSG_LEN(sizeof(int));
    __builtin_memcpy(CMSG_DATA(&control.header), &channel[1], sizeof(int));
    CHECK(sendmsg(first, &message, 0) == 1);
    byte = 'b';
    CHECK(sendmsg(first, &message, 0) == 1 && !close(channel[1]));
    message.msg_control = (void*)1;
    CHECK(recvmsg(peer, &message, 0) == -1 && errno == EFAULT);
    message.msg_control = control.buffer;
    CHECK(recvmsg(peer, &message, 0) == 1 && byte == 'a' && !message.msg_flags);
    int alias;
    __builtin_memcpy(&alias, CMSG_DATA(&control.header), sizeof(alias));
    CHECK(alias >= 3 && !fcntl(alias, F_GETFD) && !close(alias));
    struct rlimit saved;
    CHECK(!getrlimit(RLIMIT_NOFILE, &saved));
    struct rlimit limit = {3, saved.rlim_max};
    CHECK(!setrlimit(RLIMIT_NOFILE, &limit));
    CHECK(recvmsg(peer, &message, 0) == 1 && byte == 'b' && (message.msg_flags & MSG_CTRUNC));
    CHECK(!message.msg_controllen && !setrlimit(RLIMIT_NOFILE, &saved));
    CHECK(!read(channel[0], &byte, 1) && !close(channel[0]));
    CHECK(!close(first) && !close(peer));
}

/*
 * A failed second installation must return the first slot, even at the soft limit.
 */
static void CheckLocalCapacity(void) {
    int           pair[2] = {-42, -43};
    struct rlimit old;
    CHECK(!getrlimit(RLIMIT_NOFILE, &old));
    struct rlimit limit = {4, old.rlim_max};
    CHECK(!setrlimit(RLIMIT_NOFILE, &limit));
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == -1 && errno == EMFILE);
    CHECK(pair[0] == -42 && pair[1] == -43);
    CHECK(eventfd(0, 0) == 3 && !close(3));
    CHECK(!setrlimit(RLIMIT_NOFILE, &old));

    static char page[4096];
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair));
    for (int i = 0; i < 16; ++i) {
        page[0] = (char)i;
        CHECK(write(pair[0], page, sizeof(page)) == sizeof(page));
    }
    struct pollfd writer = {.fd = pair[0], .events = POLLOUT};
    CHECK(write(pair[0], page, 1) == -1 && errno == EAGAIN);
    CHECK(!poll(&writer, 1, 0));
    CHECK(read(pair[1], page, 7) == 7 && !page[0]);
    CHECK(poll(&writer, 1, 0) == 1 && (writer.revents & POLLOUT));
    CHECK(write(pair[0], "wrapped!", 8) == 7);
    CHECK(read(pair[1], page, 4089) == 4089);
    for (int i = 1; i < 16; ++i) {
        CHECK(read(pair[1], page, sizeof(page)) == sizeof(page) && page[0] == i);
    }
    CHECK(read(pair[1], page, 8) == 7 && page[0] == 'w' && page[6] == 'd');
    CHECK(!shutdown(pair[1], SHUT_RD));
    CHECK(send(pair[0], "x", 1, MSG_NOSIGNAL) == -1 && errno == EPIPE);
    CHECK(!close(pair[0]) && !close(pair[1]));

    CHECK(!socketpair(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0, pair));
    struct iovec bad[] = {
        {    page, 2},
        {(void*)1, 2}
    };
    CHECK(send(pair[0], page, 65536, 0) == -1 && errno == EMSGSIZE);
    CHECK(writev(pair[0], bad, 2) == -1 && errno == EFAULT);
    CHECK(read(pair[1], page, 1) == -1 && errno == EAGAIN);
    CHECK(write(pair[0], "data", 4) == 4);
    CHECK(write(pair[0], page, sizeof(page)) == sizeof(page));
    CHECK(readv(pair[1], bad, 2) == -1 && errno == EFAULT && page[0] == 'w');
    CHECK(read(pair[1], page, 4) == 4 && page[0] == 'd' && page[3] == 'a');
    CHECK(read(pair[1], page, sizeof(page)) == sizeof(page) && page[0] == 'w');
    CHECK(!close(pair[0]) && !close(pair[1]));
}

_Noreturn void _start(int argc, char** argv, char** environment) {
    if (argc == 2 && argv[1][0] == 'c') {
        CHECK(fcntl(700, F_GETFD) == -1 && errno == EBADF);
        CHECK(fcntl(255, F_GETFD) == 0 && fcntl(256, F_GETFD) == 0);
        CHECK(!eventfd_write(kLast, 17));
        _exit(0);
    }
    int frames = 0;
    if (argc == 2) {
        const int cold = CheckPressure();

        /*
         * Charge every BSS page before comparing physical capacity across the suite.
         */
        extern unsigned char __minios_bss_start[], __minios_bss_end[];
        uintptr_t            begin = (uintptr_t)__minios_bss_start & ~(uintptr_t)4095;
        uintptr_t            last  = ((uintptr_t)__minios_bss_end - 1) & ~(uintptr_t)4095;
        CHECK(munmap((void*)last, 4096) == -1 && errno == EINVAL);
        CHECK(mprotect((void*)last, 4096, PROT_NONE) == -1 && errno == EINVAL);
        for (uintptr_t address = begin; address < (uintptr_t)__minios_bss_end; address += 4096) {
            volatile unsigned char* byte = (volatile unsigned char*)address;
            *byte                        = *byte;
        }
        frames = CheckPressure();
        CHECK(cold >= frames + 8);
    }
    CheckReceiveBudgets();
    CheckLocalCapacity();
    CheckLocalRollback();
    CheckInheritance(environment);
    CheckMappings();
    CheckSplice();
    CheckPipeResize();
    CheckLargeVectors();
    CheckSparseLimits();
    CheckResourceLimits();
    CheckSharedSync();
    CheckFileCache();
    CheckFileFaults(frames != 0);
    CheckRings(argc == 1);
    CheckDynamicDevices();
    CheckDynamicDevices();
    for (int i = 0; i < 8; ++i) {
        CheckEvents();
        CheckFiles();
        CheckSockets();
        CheckIpv6();
        CheckLimit();
    }
    CheckPipes();
    CHECK(!frames || CheckPressure() == frames);
    CHECK(write(1, "fd-capacity OK\n", 15) == 15);
    _exit(0);
}
