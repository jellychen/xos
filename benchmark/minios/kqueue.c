/**
 * @file kqueue.c
 * @brief Exercise all MiniOS descriptor kinds, independent registrations and nested notifications.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/poll.h"
#include "user/include/stdlib.h"
#include "user/include/stdio.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/event.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/select.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/timerfd.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

static void Fail(unsigned line) {
    char message[] = "kq failed 000\n";
    message[10] += line / 100;
    message[11] += line / 10 % 10;
    message[12] += line % 10;
    write(1, message, sizeof(message) - 1);
    _exit(1);
}

#define CHECK(x)            \
    do {                    \
        if (!(x))           \
            Fail(__LINE__); \
    } while (0)

static struct timespec immediate;
static struct timespec limit = {1, 0};

static int Modify(int q, int fd, int filter, unsigned flags) {
    struct kevent change;
    EV_SET(&change, fd, filter, flags, 0, 0, &limit);
    return kevent(q, &change, 1, 0, 0, 0);
}

static struct kevent Next(int q, int fd, int filter) {
    struct kevent event;
    CHECK(kevent(q, 0, 0, &event, 1, &limit) == 1);
    CHECK(event.ident == (uintptr_t)fd && event.filter == filter && !(event.flags & EV_ERROR));
    return event;
}

static int Empty(int q) {
    struct kevent event;
    return kevent(q, 0, 0, &event, 1, &immediate) == 0;
}

static void CheckPipes(int q) {
    int pipefd[2];
    CHECK(!pipe(pipefd));
    int r = pipefd[0], w = pipefd[1];
    CHECK(!Modify(q, w, EVFILT_WRITE, EV_ADD | EV_ONESHOT));
    CHECK(Next(q, w, EVFILT_WRITE).data == 65536 && Empty(q));
    CHECK(!Modify(q, r, EVFILT_READ, EV_ADD | EV_CLEAR));
    CHECK(Empty(q) && write(w, "ab", 2) == 2);
    struct kevent event = Next(q, r, EVFILT_READ);
    CHECK(event.data == 2 && event.udata == &limit && Empty(q));
    CHECK(write(w, "c", 1) == 1 && Next(q, r, EVFILT_READ).data == 3);
    char data[3];
    CHECK(read(r, data, 3) == 3 && Empty(q));
    CHECK(!Modify(q, r, EVFILT_READ, EV_DISABLE) && write(w, "d", 1) == 1 && Empty(q));
    CHECK(!Modify(q, r, EVFILT_READ, EV_ENABLE) && Next(q, r, EVFILT_READ).data == 1);
    CHECK(!close(w));
    event = Next(q, r, EVFILT_READ);
    CHECK((event.flags & EV_EOF) && event.data == 1);
    CHECK(!close(r) && Empty(q));
}

static void CheckLocalPair(int q) {
    int ends[2];
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
    CHECK(!Modify(q, ends[0], EVFILT_READ, EV_ADD | EV_CLEAR));
    CHECK(!Modify(q, ends[1], EVFILT_WRITE, EV_ADD | EV_ONESHOT));
    CHECK(Next(q, ends[1], EVFILT_WRITE).data == 65536 && Empty(q));
    CHECK(write(ends[1], "last", 4) == 4);
    CHECK(Next(q, ends[0], EVFILT_READ).data == 4 && Empty(q));
    CHECK(!shutdown(ends[1], SHUT_WR));
    struct kevent eof = Next(q, ends[0], EVFILT_READ);
    CHECK((eof.flags & EV_EOF) && eof.data == 4);
    CHECK(!close(ends[0]) && !close(ends[1]) && Empty(q));
}

static void CheckTargets(int q) {
    CHECK(!Modify(q, 0, EVFILT_READ, EV_ADD | EV_ONESHOT));
    CHECK(write(1, "input ready\n", 12) == 12);
    Next(q, 0, EVFILT_READ);
    char input[2];
    CHECK(read(0, input, 2) == 2 && input[0] == 'z');
    CHECK(!Modify(q, 1, EVFILT_WRITE, EV_ADD | EV_ONESHOT));
    CHECK(Next(q, 1, EVFILT_WRITE).data > 0);
    int file = open("/kq-data", O_RDWR | O_CREAT | O_TRUNC, 0600);
    CHECK(file >= 0 && write(file, "file", 4) == 4 && lseek(file, 1, SEEK_SET) == 1);
    CHECK(!Modify(q, file, EVFILT_READ, EV_ADD) && !Modify(q, file, EVFILT_WRITE, EV_ADD));
    CHECK(Next(q, file, EVFILT_READ).data == 3);
    CHECK(Next(q, file, EVFILT_WRITE).data > 0);
    CHECK(Next(q, file, EVFILT_READ).data == 3);
    CHECK(!close(file) && !unlink("/kq-data") && Empty(q));
    int dir = open("/bin", O_RDONLY | O_DIRECTORY);
    CHECK(dir >= 0 && !Modify(q, dir, EVFILT_READ, EV_ADD));
    Next(q, dir, EVFILT_READ);
    CHECK(!close(dir));
    int  master = posix_openpt(O_RDWR | O_NOCTTY);
    char name[32];
    CHECK(
        master >= 0 && !grantpt(master) && !unlockpt(master) &&
        !ptsname_r(master, name, sizeof(name)));
    int slave = open(name, O_RDWR | O_NOCTTY);
    CHECK(slave >= 0 && !Modify(q, slave, EVFILT_READ, EV_ADD | EV_ONESHOT));
    CHECK(write(master, "x\n", 2) == 2);
    Next(q, slave, EVFILT_READ);
    CHECK(!Modify(q, master, EVFILT_READ, EV_ADD | EV_ONESHOT) && write(slave, "y", 1) == 1);
    Next(q, master, EVFILT_READ);
    CHECK(!close(master) && !close(slave));
    int               timer = timerfd_create(CLOCK_MONOTONIC, 0);
    struct itimerspec spec  = {
        .it_value = {0, 3000000}
    };
    CHECK(timer >= 0 && !Modify(q, timer, EVFILT_READ, EV_ADD));
    CHECK(!timerfd_settime(timer, 0, &spec, 0) && Next(q, timer, EVFILT_READ).data == 8);
    CHECK(!close(timer) && Empty(q));
}

static void CheckVnode(int q) {
    int           dir = open("/", O_RDONLY | O_DIRECTORY);
    struct kevent changes[2];
    EV_SET(changes, dir, EVFILT_VNODE, EV_ADD | EV_CLEAR, NOTE_WRITE, 0, 0);
    CHECK(dir >= 0 && !kevent(q, changes, 1, 0, 0, 0));
    int fd = open("/watch", O_RDWR | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0 && Next(q, dir, EVFILT_VNODE).fflags == NOTE_WRITE && !close(dir));
    int writer = open("/watch", O_RDWR);
    EV_SET(
        changes,
        fd,
        EVFILT_VNODE,
        EV_ADD | EV_CLEAR,
        NOTE_WRITE | NOTE_EXTEND | NOTE_RENAME | NOTE_DELETE,
        0,
        0);
    CHECK(writer >= 0 && !kevent(q, changes, 1, 0, 0, 0) && Empty(q));
    CHECK(write(writer, "ab", 2) == 2 && !rename("/watch", "/moved"));
    CHECK(Next(q, fd, EVFILT_VNODE).fflags == (NOTE_WRITE | NOTE_EXTEND | NOTE_RENAME));
    CHECK(Empty(q) && !ftruncate(writer, 1));
    CHECK(Next(q, fd, EVFILT_VNODE).fflags == NOTE_WRITE);
    CHECK(!unlink("/moved") && Next(q, fd, EVFILT_VNODE).fflags == NOTE_DELETE);
    CHECK(!close(fd) && write(writer, "c", 1) == 1 && Empty(q) && !close(writer));
}

/*
 * An old memory-backed modification must not be reported to a new watcher.
 */
static void CheckMappedVnode(int q) {
    int fd = open("/watch-map", O_RDWR | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0 && !ftruncate(fd, 4096));
    unsigned char* view = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(view != MAP_FAILED);
    view[11] = 1;
    CHECK(!msync(view, 4096, MS_SYNC));
    struct kevent note;
    EV_SET(&note, fd, EVFILT_VNODE, EV_ADD | EV_CLEAR, NOTE_WRITE, 0, 0);
    CHECK(!kevent(q, &note, 1, 0, 0, 0));
    CHECK(!msync(view, 4096, MS_SYNC) && Empty(q));
    view[11]   = 2;
    view[4095] = 3;
    CHECK(!msync(view, 4096, MS_SYNC));
    CHECK(Next(q, fd, EVFILT_VNODE).fflags == NOTE_WRITE && Empty(q));
    CHECK(!msync(view, 4096, MS_SYNC) && Empty(q));
    CHECK(!Modify(q, fd, EVFILT_VNODE, EV_DELETE));
    view[11] = 4;
    CHECK(!msync(view, 4096, MS_SYNC) && Empty(q) && !munmap(view, 4096));
    unsigned char value;
    CHECK(pread(fd, &value, 1, 11) == 1 && value == 4);
    CHECK(pread(fd, &value, 1, 4095) == 1 && value == 3);
    CHECK(!close(fd) && !unlink("/watch-map"));
}

static void CheckSockets(int q, int type) {
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
    struct sockaddr*   addr    = (struct sockaddr*)&address;
    socklen_t          size    = sizeof(address);
    int                server = socket(AF_INET, type, 0), client = socket(AF_INET, type, 0);
    CHECK(
        server >= 0 && client >= 0 && !bind(server, addr, size) &&
        !getsockname(server, addr, &size));
    if (type == SOCK_STREAM) {
        CHECK(!listen(server, 2));
    }
    CHECK(!Modify(q, server, EVFILT_READ, EV_ADD | EV_ONESHOT));
    if (type == SOCK_STREAM) {
        CHECK(!connect(client, addr, size));
        Next(q, server, EVFILT_READ);
        int connection = accept(server, 0, 0);
        CHECK(connection >= 0 && !Modify(q, connection, EVFILT_READ, EV_ADD));
        CHECK(write(client, "tcp", 3) == 3);
        CHECK(Next(q, connection, EVFILT_READ).data == 3);
        CHECK(!close(connection));
    } else {
        CHECK(sendto(client, "udp", 3, 0, addr, size) == 3);
        CHECK(Next(q, server, EVFILT_READ).data == 3);
    }
    CHECK(!close(client) && !close(server) && Empty(q));
}

static void CheckQueues(int q) {
    int                inner = kqueue(), ep = epoll_create1(0), fd = eventfd(0, 0);
    int                alias = dup(fd);
    struct epoll_event watch = {.events = EPOLLIN}, out;
    CHECK(inner >= 0 && ep >= 0 && alias >= 0);
    CHECK(!Modify(inner, fd, EVFILT_READ, EV_ADD | EV_DISPATCH));
    CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, inner, &watch));
    CHECK(!Modify(q, ep, EVFILT_READ, EV_ADD));
    CHECK(Modify(inner, q, EVFILT_READ, EV_ADD) == -1 && errno == ELOOP);
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, q, &watch) == -1 && errno == ELOOP);
    CHECK(Modify(q, q, EVFILT_READ, EV_ADD) == -1 && errno == EINVAL);
    CHECK(Empty(q) && !eventfd_write(alias, 1));
    fd_set set;
    FD_ZERO(&set);
    FD_SET(q, &set);
    struct timeval wait = {0, 0};
    CHECK(select(q + 1, &set, 0, 0, &wait) == 1 && FD_ISSET(q, &set));
    struct pollfd poller = {.fd = q, .events = POLLIN};
    CHECK(poll(&poller, 1, 0) == 1 && (poller.revents & POLLIN));
    Next(q, ep, EVFILT_READ);
    CHECK(epoll_wait(ep, &out, 1, 0) == 1);
    CHECK(Next(inner, fd, EVFILT_READ).data == 8 && Empty(inner) && Empty(q));
    CHECK(!Modify(inner, fd, EVFILT_READ, EV_ENABLE));
    CHECK(!Modify(q, inner, EVFILT_READ, EV_ADD | EV_ONESHOT));
    CHECK(!Modify(q, ep, EVFILT_READ, EV_DELETE));
    Next(q, inner, EVFILT_READ);
    CHECK(!close(fd) && Empty(inner));
    int reused = eventfd(3, 0);
    CHECK(reused == fd && Empty(inner) && Empty(q));
    CHECK(!close(reused) && !close(alias) && !close(inner) && !close(ep));
}

static void CheckChanges(int q) {
    struct kevent changes[2], events[3];
    EV_SET(changes, 17, EVFILT_USER, EV_ADD | EV_RECEIPT | EV_CLEAR, NOTE_FFCOPY | 5, 9, &limit);
    EV_SET(changes + 1, 999, EVFILT_READ, EV_ADD | EV_RECEIPT, 0, 0, 0);
    CHECK(kevent(q, changes, 2, events, 3, 0) == 2);
    CHECK(events[0].flags == EV_ERROR && !events[0].data);
    CHECK(events[1].flags == EV_ERROR && events[1].data == EBADF);
    EV_SET(changes, 17, EVFILT_USER, 0, NOTE_FFOR | NOTE_TRIGGER | 2, 0, 0);
    CHECK(kevent(q, changes, 1, events, 3, &immediate) == 1);
    CHECK(events->fflags == 7 && events->data == 9 && events->udata == &limit && Empty(q));
    CHECK(!Modify(q, 17, EVFILT_USER, EV_DELETE));
    CHECK(Modify(q, 17, EVFILT_USER, EV_DELETE) == -1 && errno == ENOENT);
    EV_SET(changes, 42, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_USECONDS, 5000, 0);
    CHECK(kevent(q, changes, 1, events, 3, &limit) == 1);
    CHECK(events->filter == EVFILT_TIMER && events->data >= 1 && Empty(q));
    EV_SET(changes, 42, EVFILT_TIMER, EV_ADD, 0, 2, 0);
    CHECK(!kevent(q, changes, 1, 0, 0, 0));
    struct timespec delay = {0, 12000000};
    CHECK(!nanosleep(&delay, 0) && Next(q, 42, EVFILT_TIMER).data >= 2);
    CHECK(!Modify(q, 42, EVFILT_TIMER, EV_DELETE));
    CHECK(kevent(q, 0, 0, events, 1, &delay) == 0);
    CHECK(kevent(q, 0, 1, events, 1, 0) == -1 && errno == EFAULT);
    CHECK(kevent(q, 0, -1, events, 1, 0) == -1 && errno == EINVAL);
    CHECK(kevent(q, 0, 0, 0, 1, 0) == -1 && errno == EFAULT);
}

/*
 * Check batch delivery across page boundaries, then close a queue before its sources.
 */
static void CheckBatch(void) {
    enum {
        kCount = 192
    };

    static int           sources[kCount];
    static struct kevent changes[kCount], events[kCount];
    for (int round = 0; round < 3; ++round) {
        int q = kqueue();
        CHECK(q >= 0);
        for (int i = 0; i < kCount; ++i) {
            sources[i] = eventfd(1, 0);
            CHECK(sources[i] >= 0);
            EV_SET(changes + i, sources[i], EVFILT_READ, EV_ADD, 0, 0, &sources[i]);
        }
        CHECK(kevent(q, changes, kCount, events, kCount, &immediate) == kCount);
        for (int i = 0; i < kCount; ++i) {
            CHECK(events[i].udata == &sources[i] && events[i].data == 8);
        }
        CHECK(!close(q));
        for (int i = 0; i < kCount; ++i) {
            CHECK(!close(sources[i]));
        }
    }
}

/*
 * Closing inherited slots must not erase the parent's descriptor subscriptions.
 */
static void CheckWakeup(int q) {
    int ends[2];
    CHECK(!pipe(ends) && !Modify(q, ends[0], EVFILT_READ, EV_ADD | EV_ONESHOT));
    int child = fork();
    CHECK(child >= 0);
    if (!child) {
        struct timespec delay = {0, 5000000};
        CHECK(!close(ends[0]) && !close(q) && !nanosleep(&delay, 0));
        CHECK(write(ends[1], "wake", 4) == 4);
        _exit(0);
    }
    CHECK(!close(ends[1]) && Next(q, ends[0], EVFILT_READ).data == 4);
    int status;
    CHECK(waitpid(child, &status, 0) == child && !status);
    CHECK(!close(ends[0]) && Empty(q));
}

_Noreturn void _start(void) {
    int q = kqueue();
    CHECK(q >= 0 && Empty(q));
    CheckChanges(q);
    CheckPipes(q);
    CheckLocalPair(q);
    CheckTargets(q);
    CheckVnode(q);
    CheckMappedVnode(q);
    CheckSockets(q, SOCK_DGRAM);
    CheckSockets(q, SOCK_STREAM);
    CheckQueues(q);
    CheckWakeup(q);
    CheckBatch();
    CHECK(!close(q));
    write(1, "kqueue OK\n", 10);
    _exit(0);
}
