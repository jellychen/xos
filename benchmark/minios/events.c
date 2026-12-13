/**
 * @file events.c
 * @brief Shared reference and native AArch64 regression for notification descriptors.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/ioctl.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/select.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/un.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/timerfd.h"
#include "user/include/unistd.h"
#else
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <unistd.h>
#define epoll_pwait2(fd, ev, n, t, mask) syscall(SYS_epoll_pwait2, fd, ev, n, t, mask, 8)
#endif

static void Fail(unsigned line) {
    char message[] = "events failed 000\n";
    message[14] += line / 100;
    message[15] += line / 10 % 10;
    message[16] += line % 10;
    write(1, message, sizeof(message) - 1);
    _exit(1);
}

#define CHECK(expression)   \
    do {                    \
        if (!(expression))  \
            Fail(__LINE__); \
    } while (0)

static void* Produce(void* context) {
    struct timespec delay = {0, 3000000};
    CHECK(!nanosleep(&delay, 0));
    CHECK(!eventfd_write(*(int*)context, 9));
    return 0;
}

static volatile sig_atomic_t delivered;

static void CatchSignal(int number) {
    delivered = number;
}

static void CheckMask(int set) {
    sigset_t           blocked, original, restored;
    struct epoll_event event;
    CHECK(signal(SIGUSR1, CatchSignal) != SIG_ERR);
    CHECK(!sigemptyset(&blocked) && !sigaddset(&blocked, SIGUSR1));
    CHECK(!sigprocmask(SIG_BLOCK, &blocked, &original) && !raise(SIGUSR1));
    CHECK(!delivered);
    CHECK(epoll_pwait(set, &event, 1, 100, &original) == -1 && errno == EINTR);
    CHECK(delivered == SIGUSR1);
    CHECK(!sigprocmask(SIG_SETMASK, &original, &restored) && sigismember(&restored, SIGUSR1));
}

static void* WaitExclusive(void* context) {
    int*               state = context;
    struct epoll_event output;
    state[1] = epoll_wait(state[0], &output, 1, 100);
    return 0;
}

static void CheckExclusive(void) {
    int source     = eventfd(0, EFD_NONBLOCK);
    int sets[2][2] = {
        {epoll_create1(0), -1},
        {epoll_create1(0), -1}
    };
    pthread_t          workers[2];
    struct epoll_event interest = {.events = EPOLLIN | EPOLLEXCLUSIVE | EPOLLET};
    for (int i = 0; i < 2; ++i) {
        CHECK(!epoll_ctl(sets[i][0], EPOLL_CTL_ADD, source, &interest));
        CHECK(!pthread_create(&workers[i], 0, WaitExclusive, sets[i]));
    }
    struct timespec delay = {0, 5000000};
    CHECK(!nanosleep(&delay, 0) && !eventfd_write(source, 1));
    for (int i = 0; i < 2; ++i) {
        CHECK(!pthread_join(workers[i], 0) && sets[i][1] >= 0 && !close(sets[i][0]));
    }
    CHECK(sets[0][1] + sets[1][1] >= 1);
#ifdef MINIOS_NATIVE_POSIX
    CHECK(sets[0][1] + sets[1][1] == 1);
#endif
    CHECK(!close(source));
}

/*
 * Compare the native SDK and the same static musl ELF on MiniOS and the reference kernel.
 */
static void CheckRuntimeLimits(void) {
    struct rlimit original, observed;
    CHECK(!getrlimit(RLIMIT_NOFILE, &original) && original.rlim_cur >= 32);
    struct rlimit reduced = {32, original.rlim_max};
    CHECK(!setrlimit(RLIMIT_NOFILE, &reduced));
    CHECK(!getrlimit(RLIMIT_NOFILE, &observed) && observed.rlim_cur == 32);
    int ends[2];
    CHECK(!pipe(ends));
    CHECK(fcntl(ends[0], F_DUPFD, 32) == -1 && errno == EINVAL);
    CHECK(fcntl(ends[0], F_SETPIPE_SZ, 4097) == 8192);
    CHECK(fcntl(ends[1], F_GETPIPE_SZ) == 8192);
    CHECK(!close(ends[0]) && !close(ends[1]));
    CHECK(!setrlimit(RLIMIT_NOFILE, &original));
}

/*
 * The exact same local socket checks run in the reference kernel and MiniOS comparison images.
 */
static void CheckLocalStreams(void) {
    int pair[2];
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, pair));
    CHECK(fcntl(pair[0], F_GETFD) == FD_CLOEXEC && (fcntl(pair[1], F_GETFL) & O_NONBLOCK));
    struct sockaddr_un name;
    socklen_t          size = sizeof(name);
    CHECK(!getsockname(pair[0], (struct sockaddr*)&name, &size));
    CHECK(size == sizeof(name.sun_family) && name.sun_family == AF_UNIX);
    int type;
    size = sizeof(type);
    CHECK(!getsockopt(pair[1], SOL_SOCKET, SO_TYPE, &type, &size) && type == SOCK_STREAM);
    char buf[8];
    CHECK(read(pair[0], buf, 1) < 0 && errno == EAGAIN);
    int                set   = epoll_create1(0);
    struct epoll_event event = {.events = EPOLLIN | EPOLLRDHUP | EPOLLET, .data.fd = pair[1]};
    CHECK(set >= 0 && !epoll_ctl(set, EPOLL_CTL_ADD, pair[1], &event));
    CHECK(!epoll_wait(set, &event, 1, 0));
    int copy = dup(pair[0]);
    CHECK(copy >= 0 && !close(pair[0]));
    CHECK(send(copy, "ping", 4, 0) == 4);
    CHECK(epoll_wait(set, &event, 1, 100) == 1 && (event.events & EPOLLIN));
    CHECK(!epoll_wait(set, &event, 1, 0));
    CHECK(recv(pair[1], buf, 2, MSG_PEEK) == 2 && buf[1] == 'i');
    int pending;
    CHECK(!ioctl(pair[1], FIONREAD, &pending) && pending == 4);
    CHECK(!shutdown(copy, SHUT_WR));
    CHECK(epoll_wait(set, &event, 1, 100) == 1 && (event.events & EPOLLRDHUP));
    CHECK(send(copy, "x", 1, MSG_NOSIGNAL) == -1 && errno == EPIPE);
    CHECK(read(pair[1], buf, 8) == 4 && buf[3] == 'g' && !read(pair[1], buf, 1));
    CHECK(write(pair[1], "reply", 5) == 5);
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(copy, &readable);
    struct timeval now = {0, 0};
    CHECK(select(copy + 1, &readable, 0, 0, &now) == 1 && FD_ISSET(copy, &readable));
    CHECK(read(copy, buf, 5) == 5 && buf[4] == 'y');
    CHECK(!close(copy) && !close(pair[1]) && !close(set));
}

static void CheckLocalMessages(int kind) {
    int pair[2];
    CHECK(!socketpair(AF_LOCAL, kind, 0, pair));
    char         input[]    = "123456";
    char         out[8]     = {0};
    struct iovec segments[] = {
        {    input, 3},
        {input + 3, 3}
    };
    CHECK(writev(pair[1], segments, 2) == 6 && send(pair[1], "end", 3, 0) == 3);
    CHECK(recv(pair[0], out, 2, MSG_PEEK | MSG_TRUNC) == 6 && out[1] == '2');
    CHECK(recv(pair[0], out, 4, 0) == 4 && out[3] == '4');
    struct iovec parts[] = {
        {    out, 1},
        {out + 5, 3}
    };
    CHECK(readv(pair[0], parts, 2) == 3 && out[0] == 'e' && out[6] == 'd');
    CHECK(!send(pair[1], "", 0, 0));
    struct pollfd item = {.fd = pair[0], .events = POLLIN};
    CHECK(poll(&item, 1, 0) == 1 && (item.revents & POLLIN));
    CHECK(!recv(pair[0], out, 1, 0));
    CHECK(recv(pair[0], out, 1, MSG_DONTWAIT) == -1 && errno == EAGAIN);
    CHECK(!close(pair[0]) && !close(pair[1]));
}

static void CheckLocalFork(void) {
    int pair[2];
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    int child = fork();
    CHECK(child >= 0);
    char data;
    if (!child) {
        CHECK(!close(pair[0]));
        CHECK(read(pair[1], &data, 1) == 1 && data == 'A');
        CHECK(write(pair[1], "B", 1) == 1 && !close(pair[1]));
        _exit(0);
    }
    CHECK(!close(pair[1]) && write(pair[0], "A", 1) == 1);
    CHECK(read(pair[0], &data, 1) == 1 && data == 'B' && !read(pair[0], &data, 1));
    int status;
    CHECK(waitpid(child, &status, 0) == child && !status && !close(pair[0]));
}

/*
 * Use aligned control storage even when the payload is just one byte.
 */
union RightsBuffer {
    /**
     * @brief Aligned view of the control message header.
     */
    struct cmsghdr header;

    /**
     * @brief Control storage for up to two transferred descriptors.
     */
    unsigned char bytes[CMSG_SPACE(2 * sizeof(int))];
};

static int SendRights(int socketFd, int first, int second) {
    union RightsBuffer control = {0};
    char               data[]  = "AB";
    struct iovec       parts[] = {
        {    data, 1},
        {data + 1, 1}
    };
    struct msghdr msg = {
        .msg_iov        = parts,
        .msg_iovlen     = 2,
        .msg_control    = control.bytes,
        .msg_controllen = sizeof(control)};
    struct cmsghdr* item    = CMSG_FIRSTHDR(&msg);
    item->cmsg_type         = SCM_RIGHTS;
    item->cmsg_level        = SOL_SOCKET;
    item->cmsg_len          = CMSG_LEN(2 * sizeof(int));
    const int descriptors[] = {first, second};
    __builtin_memcpy(CMSG_DATA(item), descriptors, sizeof(descriptors));
    return sendmsg(socketFd, &msg, MSG_NOSIGNAL);
}

static void ReceiveRights(int fd, int peek) {
    union RightsBuffer control = {0};
    char               data[2] = {0};
    struct iovec       vector  = {data, sizeof(data)};
    struct msghdr      msg     = {
        .msg_iov        = &vector,
        .msg_iovlen     = 1,
        .msg_control    = control.bytes,
        .msg_controllen = sizeof(control)};
    CHECK(recvmsg(fd, &msg, MSG_CMSG_CLOEXEC | peek) == 2);
    CHECK(data[0] == 'A' && data[1] == 'B' && !(msg.msg_flags & MSG_CTRUNC));
    struct cmsghdr* item = CMSG_FIRSTHDR(&msg);
    CHECK(item && item->cmsg_type == SCM_RIGHTS && item->cmsg_level == SOL_SOCKET);
    CHECK(item->cmsg_len == CMSG_LEN(2 * sizeof(int)) && !CMSG_NXTHDR(&msg, item));
    int received[2];
    __builtin_memcpy(received, CMSG_DATA(item), sizeof(received));
    CHECK(received[0] != received[1] && fcntl(received[0], F_GETFD) == FD_CLOEXEC);
    CHECK(fcntl(received[1], F_GETFD) == FD_CLOEXEC);
    if (!peek) {
        char value;
        CHECK(read(received[0], &value, 1) == 1 && value == 'x');
        CHECK(read(received[1], &value, 1) == 1 && value == 'y');
    }
    CHECK(!close(received[0]) && !close(received[1]));
}

static void CheckPathListener(int type) {
    const struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = "/ipc.sock"};
    const struct sockaddr*   name    = (const struct sockaddr*)&address;
    int                      server  = socket(AF_UNIX, type | SOCK_CLOEXEC, 0);
    CHECK(server >= 0 && !bind(server, name, sizeof(address)) && !listen(server, 2));
    struct stat info;
    CHECK(!stat(address.sun_path, &info) && S_ISSOCK(info.st_mode));
    int child = fork();
    CHECK(child >= 0);
    if (!child) {
        CHECK(!close(server));
        int client = socket(AF_UNIX, type, 0);
        CHECK(client >= 0 && bind(client, name, sizeof(address)) == -1 && errno == EADDRINUSE);
        CHECK(!connect(client, name, sizeof(address)));
        struct sockaddr_un peer;
        socklen_t          length = sizeof(peer);
        CHECK(!getpeername(client, (struct sockaddr*)&peer, &length));
        CHECK(length == sizeof(peer.sun_family) + sizeof("/ipc.sock") && peer.sun_path[1] == 'i');
        int file = open("/ipc.data", O_CREAT | O_TRUNC | O_RDWR, 0600);
        CHECK(file >= 0 && !unlink("/ipc.data") && write(file, "xy", 2) == 2);
        CHECK(lseek(file, 0, SEEK_SET) == 0 && SendRights(client, file, file) == 2);
        CHECK(!close(file) && !close(client));
        _exit(0);
    }
    struct pollfd pending = {.fd = server, .events = POLLIN};
    CHECK(poll(&pending, 1, 3000) == 1 && (pending.revents & POLLIN));
    struct rlimit limit, saved;
    CHECK(!getrlimit(RLIMIT_NOFILE, &saved));
    limit          = saved;
    limit.rlim_cur = 3;
    CHECK(!setrlimit(RLIMIT_NOFILE, &limit));
    CHECK(accept(server, 0, 0) == -1 && errno == EMFILE);
    CHECK(!setrlimit(RLIMIT_NOFILE, &saved));
    int client = accept4(server, 0, 0, SOCK_CLOEXEC | SOCK_NONBLOCK);
    CHECK(client >= 0 && fcntl(client, F_GETFD) == FD_CLOEXEC);
    CHECK((fcntl(client, F_GETFL) & O_NONBLOCK) && !poll(&pending, 1, 0));
    int status;
    CHECK(waitpid(child, &status, 0) == child && !status);
    CHECK(!unlink(address.sun_path));
    int fresh = socket(AF_UNIX, type | SOCK_NONBLOCK, 0);
    CHECK(fresh >= 0 && !bind(fresh, name, sizeof(address)) && !listen(fresh, 1));
    CHECK(accept(fresh, 0, 0) == -1 && errno == EAGAIN);
    CHECK(!close(server) && !close(fresh));
    int stale = socket(AF_UNIX, type, 0);
    CHECK(stale >= 0 && connect(stale, name, sizeof(address)) == -1 && errno == ECONNREFUSED);
    CHECK(!close(stale) && !unlink(address.sun_path));
    ReceiveRights(client, MSG_PEEK);
    ReceiveRights(client, 0);
    char byte;
    CHECK(!read(client, &byte, 1) && !close(client));
}

static void CheckRightsCleanup(void) {
    int pair[2], channel[2];
    CHECK(!socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) && !pipe(channel));
    CHECK(SendRights(pair[0], channel[1], -1) == -1 && errno == EBADF);
    char data[2];
    CHECK(recv(pair[1], data, 2, MSG_DONTWAIT) == -1 && errno == EAGAIN);
    CHECK(SendRights(pair[0], channel[1], channel[1]) == 2);
    CHECK(SendRights(pair[0], channel[1], channel[1]) == 2 && !close(channel[1]));
    struct iovec  vector = {data, 1};
    struct msghdr msg    = {.msg_iov = &vector, .msg_iovlen = 1};
    CHECK(recvmsg(pair[1], &msg, 0) == 1 && data[0] == 'A');
    CHECK((msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) == (MSG_TRUNC | MSG_CTRUNC));
    CHECK(!close(pair[0]) && !close(pair[1]));
    CHECK(!read(channel[0], data, 1) && !close(channel[0]));
}

void CheckEvents(void) {
    CheckPathListener(SOCK_STREAM);
    CheckPathListener(SOCK_SEQPACKET);
    CheckRightsCleanup();
    CheckLocalStreams();
    CheckLocalMessages(SOCK_DGRAM);
    CheckLocalMessages(SOCK_SEQPACKET);
    CheckLocalFork();
    CheckRuntimeLimits();
    CheckExclusive();
    struct epoll_event input = {.events = EPOLLIN | EPOLLET, .data.u64 = 0xabcdef1234567890ull};
    struct epoll_event output[4];
    eventfd_t          value;
    int                set = epoll_create1(EPOLL_CLOEXEC);
    int                fd  = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    CHECK(set >= 0 && fd >= 0 && fcntl(set, F_GETFD) == FD_CLOEXEC);
    CHECK(fcntl(fd, F_GETFD) == FD_CLOEXEC && (fcntl(fd, F_GETFL) & O_NONBLOCK));
#ifdef MINIOS_NATIVE_POSIX
    struct epoll_params params = {
        .busy_poll_usecs = 25, .busy_poll_budget = 8, .prefer_busy_poll = 1};
    struct epoll_params current = {0};
    CHECK(!ioctl(set, EPIOCSPARAMS, &params) && !ioctl(set, EPIOCGPARAMS, &current));
    CHECK(
        current.busy_poll_usecs == 25 && current.busy_poll_budget == 8 && current.prefer_busy_poll);
    params.prefer_busy_poll = 2;
    CHECK(ioctl(set, EPIOCSPARAMS, &params) == -1 && errno == EINVAL);
#endif
    CheckMask(set);
    CHECK(epoll_create(0) == -1 && errno == EINVAL);
    CHECK(eventfd_read(fd, &value) == -1 && errno == EAGAIN);
    CHECK(eventfd_write(fd, UINT64_MAX) == -1 && errno == EINVAL);
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, fd, &input));
    CHECK(epoll_ctl(set, EPOLL_CTL_ADD, fd, &input) == -1 && errno == EEXIST);

    /*
     * A producer can become empty again before an immediate wait consumes its edge.
     */
    CHECK(!eventfd_write(fd, 5) && !eventfd_read(fd, &value) && value == 5);
    CHECK(!epoll_wait(set, output, 4, 0));
    CHECK(!eventfd_write(fd, 4));
    CHECK(epoll_wait(set, output, 4, 0) == 1 && output[0].data.u64 == input.data.u64);
    CHECK(!epoll_wait(set, output, 1, 0));
    CHECK(!eventfd_write(fd, 3));
    CHECK(epoll_wait(set, output, 1, 0) == 1 && !eventfd_read(fd, &value) && value == 7);
    CHECK(!eventfd_write(fd, UINT64_MAX - 1));
    CHECK(eventfd_write(fd, 1) == -1 && errno == EAGAIN);
    CHECK(!eventfd_read(fd, &value) && value == UINT64_MAX - 1);
    input.events = EPOLLIN | EPOLLONESHOT;
    CHECK(!epoll_ctl(set, EPOLL_CTL_MOD, fd, &input));
    pthread_t producer;
    CHECK(!pthread_create(&producer, 0, Produce, &fd));
    sigset_t mask;
    sigemptyset(&mask);
    CHECK(epoll_pwait(set, output, 1, 1000, &mask) == 1 && !pthread_join(producer, 0));
    CHECK(!epoll_wait(set, output, 1, 0));
    CHECK(!epoll_ctl(set, EPOLL_CTL_MOD, fd, &input));
    const struct timespec timeout = {0, 2000000};
    CHECK(epoll_pwait2(set, output, 1, &timeout, &mask) == 1);
    CHECK(!eventfd_read(fd, &value) && value == 9);
    CHECK(!epoll_pwait2(set, output, 1, &timeout, 0));
    CHECK(!epoll_ctl(set, EPOLL_CTL_DEL, fd, 0));
    CHECK(epoll_ctl(set, EPOLL_CTL_DEL, fd, 0) < 0 && errno == ENOENT);
    CHECK(!close(fd));

    int sem      = eventfd(2, EFD_SEMAPHORE);
    int alias    = dup(sem);
    int parent   = epoll_create(1);
    input.events = EPOLLIN;
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, sem, &input));
    input.data.u64 = 2;
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, alias, &input));
    CHECK(!epoll_ctl(parent, EPOLL_CTL_ADD, set, &input));
    CHECK(epoll_ctl(set, EPOLL_CTL_ADD, parent, &input) < 0 && errno == ELOOP);
    CHECK(epoll_ctl(set, EPOLL_CTL_ADD, set, &input) < 0 && errno == EINVAL);
    CHECK(!close(sem) && epoll_wait(parent, output, 1, 0) == 1);
    CHECK(epoll_wait(set, output, 1, 0) == 1);
    uint64_t first = output[0].data.u64;
    CHECK(epoll_wait(set, output, 1, 0) == 1 && first != output[0].data.u64);
    CHECK(!eventfd_read(alias, &value) && value == 1);
    CHECK(epoll_wait(set, output, 4, 0) == 2);
    CHECK(!close(alias) && !epoll_wait(parent, output, 1, 0));
    CHECK(!close(parent));

    int ends[2];
    CHECK(!pipe(ends));
    input.events = EPOLLIN | EPOLLEXCLUSIVE;
    CHECK(!epoll_ctl(set, EPOLL_CTL_ADD, ends[0], &input));
    CHECK(epoll_ctl(set, EPOLL_CTL_MOD, ends[0], &input) < 0 && errno == EINVAL);
    CHECK(write(ends[1], "p", 1) == 1 && epoll_wait(set, output, 1, 0) == 1);
    CHECK(!close(ends[1]) && epoll_wait(set, output, 1, 0) == 1 && (output[0].events & EPOLLHUP));
    CHECK(!close(ends[0]));

    int               timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    struct itimerspec spec  = {
        {0, 1000000},
        {0, 2000000}
    };
    struct itimerspec old;
    input.events = EPOLLIN;
    CHECK(timer >= 0 && !epoll_ctl(set, EPOLL_CTL_ADD, timer, &input));
    CHECK(!timerfd_settime(timer, 0, &spec, &old) && !old.it_value.tv_sec && !old.it_value.tv_nsec);
    CHECK(epoll_wait(set, output, 1, 1000) == 1 && output[0].events == EPOLLIN);
    struct timespec delay = {0, 5000000};
    CHECK(!nanosleep(&delay, 0));
    CHECK(read(timer, &value, sizeof(value)) == 8 && value >= 2);
    CHECK(!timerfd_gettime(timer, &old) && old.it_interval.tv_nsec == 1000000);
    spec = (struct itimerspec){
        {0, 0},
        {0, 0}
    };
    CHECK(!timerfd_settime(timer, 0, &spec, 0));
    CHECK(read(timer, &value, 8) == -1 && errno == EAGAIN);
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &spec.it_value));
    CHECK(!timerfd_settime(timer, TFD_TIMER_ABSTIME, &spec, 0));
    struct pollfd pollset = {.fd = set, .events = POLLIN};
    CHECK(poll(&pollset, 1, 1000) == 1 && pollset.revents == POLLIN);
    CHECK(read(timer, &value, 8) == 8 && value == 1);
    CHECK(!close(timer) && !close(set));
    timer         = timerfd_create(CLOCK_MONOTONIC, 0);
    spec.it_value = (struct timespec){0, 2000000};
    CHECK(!timerfd_settime(timer, 0, &spec, 0));
    CHECK(read(timer, &value, 8) == 8 && value == 1 && !close(timer));
    static const char report[] = "events OK\n";
    CHECK(write(1, report, sizeof(report) - 1) == sizeof(report) - 1);
}

#ifdef MINIOS_NATIVE_POSIX
_Noreturn void _start(void) {
    CheckEvents();
    _exit(0);
}
#elif !defined(MINIOS_COMPARE)
int main(void) {
    CheckEvents();
    return 0;
}
#endif
