/**
 * @file io-ring.c
 * @brief Exercise the queue ABI by publishing SQ indices and consuming mapped CQ records.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/event.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/io_uring.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/timerfd.h"
#include "user/include/unistd.h"

static _Noreturn void Fail(unsigned line) {
    char message[] = "ring failed 000\n";
    message[12] += line / 100;
    message[13] += line / 10 % 10;
    message[14] += line % 10;
    write(1, message, sizeof(message) - 1);
    _exit(1);
}

#define CHECK(expr)         \
    do {                    \
        if (!(expr))        \
            Fail(__LINE__); \
    } while (0)

static struct io_uring_params layout;
static unsigned char*         sq;
static unsigned char*         cq;
static struct io_uring_sqe*   requests;
static unsigned               tail, head;
static int                    ring;

static void Push(struct io_uring_sqe request) {
    unsigned index                                 = tail % layout.sq_entries;
    requests[index]                                = request;
    ((unsigned*)(sq + layout.sq_off.array))[index] = index;
    __atomic_store_n((unsigned*)(sq + layout.sq_off.tail), ++tail, __ATOMIC_RELEASE);
}

static void Pop(uint64_t tag, int expected) {
    unsigned published = __atomic_load_n((unsigned*)(cq + layout.cq_off.tail), __ATOMIC_ACQUIRE);
    CHECK(published != head);
    struct io_uring_cqe* data   = (struct io_uring_cqe*)(cq + layout.cq_off.cqes);
    struct io_uring_cqe  result = data[head % layout.cq_entries];
    CHECK(result.user_data == tag && result.res == expected && !result.flags);
    __atomic_store_n((unsigned*)(cq + layout.cq_off.head), ++head, __ATOMIC_RELEASE);
}

/*
 * Exercise three different unlink positions and descriptor reuse on a shared source.
 */
static void CheckSharedSource(void) {
    int fd = eventfd(0, 0), alias = dup(fd);
    CHECK(fd >= 0 && alias >= 0);
    struct io_uring_sqe op = {.opcode = IORING_OP_POLL_ADD, .fd = fd, .poll_events = POLLIN};
    for (unsigned i = 0; i < 3; ++i) {
        op.user_data = 300 + i;
        Push(op);
    }
    Push((struct io_uring_sqe){.opcode = IORING_OP_POLL_REMOVE, .addr = 301, .user_data = 303});
    CHECK(io_uring_enter(ring, 4, 0, 0, 0, 0) == 4);
    Pop(301, -ECANCELED);
    Pop(303, 0);
    CHECK(!close(fd) && eventfd(0, 0) == fd);
    CHECK(!eventfd_write(fd, 1) && *(unsigned*)(cq + layout.cq_off.tail) == head);
    CHECK(!eventfd_write(alias, 1));
    Pop(300, POLLIN);
    Pop(302, POLLIN);
    CHECK(!close(fd) && !close(alias));

    /*
     * Cancel the last request while its source is already on the ready list.
     */
    fd = eventfd(0, 0);
    CHECK(fd >= 0);
    eventfd_t one = 1;
    op.fd         = fd;
    op.user_data  = 304;
    Push(op);
    Push((struct io_uring_sqe){
        .opcode    = IORING_OP_WRITE,
        .fd        = fd,
        .addr      = (uintptr_t)&one,
        .len       = sizeof(one),
        .user_data = 305});
    Push((struct io_uring_sqe){.opcode = IORING_OP_ASYNC_CANCEL, .addr = 304, .user_data = 306});
    CHECK(io_uring_enter(ring, 3, 0, 0, 0, 0) == 3);
    Pop(305, sizeof(one));
    Pop(304, -ECANCELED);
    Pop(306, 0);
    CHECK(!eventfd_read(fd, &one) && one == 1 && !close(fd));
}

/*
 * Exit removes only the child's pending operation from a ring shared after fork.
 */
static void CheckOwnerExit(void) {
    int fd = eventfd(0, 0);
    CHECK(fd >= 0);
    struct io_uring_sqe op = {
        .opcode = IORING_OP_POLL_ADD, .fd = fd, .poll_events = POLLIN, .user_data = 310};
    Push(op);
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        op.user_data = 311;
        Push(op);
        CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
        _exit(0);
    }
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && !status);
    ++tail;
    Pop(311, -ECANCELED);
    CHECK(!eventfd_write(fd, 1));
    Pop(310, POLLIN);
    CHECK(!close(fd));
}

/*
 * A read frees space for a pending eventfd writer, which must retry immediately.
 */
static void CheckDependentIo(void) {
    int fd = eventfd(0, 0);
    CHECK(fd >= 0);
    eventfd_t maximum = UINT64_MAX - 1, one = 1, value;
    CHECK(!eventfd_write(fd, maximum));
    struct io_uring_sqe out = {
        .opcode    = IORING_OP_WRITE,
        .fd        = fd,
        .addr      = (uintptr_t)&one,
        .len       = sizeof(one),
        .user_data = 320};
    Push(out);
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    CHECK(!eventfd_read(fd, &value) && value == maximum);
    Pop(320, sizeof(one));
    CHECK(!eventfd_read(fd, &value) && value == 1);
    eventfd_t           a = 0, b = 0;
    struct io_uring_sqe in = {
        .opcode    = IORING_OP_READ,
        .fd        = fd,
        .addr      = (uintptr_t)&a,
        .len       = sizeof(a),
        .user_data = 321};
    Push(in);
    in.addr      = (uintptr_t)&b;
    in.user_data = 322;
    Push(in);
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == 2);
    CHECK(!eventfd_write(fd, 7));
    Pop(321, sizeof(a));
    CHECK(a == 7 && b == 0 && *(unsigned*)(cq + layout.cq_off.tail) == head);
    CHECK(!eventfd_write(fd, 8));
    Pop(322, sizeof(b));
    CHECK(b == 8 && !close(fd));
}

/*
 * Only the second timer read satisfies min_complete. The first must rearm the clock.
 */
static void CheckPeriodicMinimum(void) {
    int               fd   = timerfd_create(CLOCK_MONOTONIC, 0);
    struct itimerspec tick = {
        .it_interval = {0, 10000000},
          .it_value = {0, 10000000}
    };
    uint64_t results[2] = {0, 0};
    CHECK(fd >= 0 && !timerfd_settime(fd, 0, &tick, 0));
    for (int i = 0; i < 2; ++i) {
        Push((struct io_uring_sqe){
            .opcode    = IORING_OP_READ,
            .fd        = fd,
            .addr      = (uintptr_t)&results[i],
            .len       = sizeof(uint64_t),
            .user_data = 340 + i});
    }
    CHECK(io_uring_enter(ring, 2, 2, IORING_ENTER_GETEVENTS, 0, 0) == 2);
    Pop(340, sizeof(uint64_t));
    Pop(341, sizeof(uint64_t));
    CHECK(results[0] && results[1] && !close(fd));
}

static void* CloseAlias(void* arg) {
    const struct timespec delay = {0, 3000000};
    CHECK(!nanosleep(&delay, 0));
    CHECK(!close(*(int*)arg));
    return 0;
}

/*
 * A close must wake just this slot even when the ring has another live alias.
 */
static void CheckWaitClose(void) {
    int       alias = dup(ring);
    pthread_t closer;
    CHECK(alias >= 0 && !pthread_create(&closer, 0, CloseAlias, &alias));
    CHECK(io_uring_enter(alias, 0, 1, IORING_ENTER_GETEVENTS, 0, 0) == -1 && errno == EBADF);
    CHECK(!pthread_join(closer, 0));
}

static void CheckDeferred(void) {
    int  ends[2];
    char bytes[4] = {0};
    CHECK(!pipe(ends));
    struct io_uring_sqe request = {
        .opcode    = IORING_OP_READ,
        .fd        = ends[0],
        .addr      = (uintptr_t)bytes,
        .len       = 4,
        .user_data = 91};
    Push(request);
    CHECK(
        io_uring_enter(ring, 1, 0, 0, 0, 0) == 1 && *(unsigned*)(cq + layout.cq_off.tail) == head);
    CHECK(write(ends[1], "live", 4) == 4);
    CHECK(io_uring_enter(ring, 0, 1, IORING_ENTER_GETEVENTS, 0, 0) == 0);
    Pop(91, 4);
    CHECK(bytes[0] == 'l' && bytes[3] == 'e');
    Push(request);
    Push((struct io_uring_sqe){.opcode = IORING_OP_ASYNC_CANCEL, .addr = 91, .user_data = 92});
    CHECK(io_uring_enter(ring, 2, 2, IORING_ENTER_GETEVENTS, 0, 0) == 2);
    Pop(91, -ECANCELED);
    Pop(92, 0);
    CHECK(fcntl(ends[0], F_SETPIPE_SZ, 4096) == 4096);
    static char full[4096];
    CHECK(write(ends[1], full, 4096) == 4096);
    request.opcode = IORING_OP_WRITE;
    request.fd     = ends[1];
    Push(request);
    CHECK(
        io_uring_enter(ring, 1, 0, 0, 0, 0) == 1 && *(unsigned*)(cq + layout.cq_off.tail) == head);
    CHECK(read(ends[0], full, sizeof(full)) == 4096);
    Pop(91, 4);
    CHECK(read(ends[0], full, 4) == 4 && full[0] == 'l');
    CHECK(!close(ends[0]) && !close(ends[1]));
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
    request.fd     = ends[0];
    request.opcode = IORING_OP_READ;
    Push(request);
    CHECK(
        io_uring_enter(ring, 1, 0, 0, 0, 0) == 1 && *(unsigned*)(cq + layout.cq_off.tail) == head);
    CHECK(write(ends[1], "pair", 4) == 4);
    Pop(91, 4);
    CHECK(bytes[0] == 'p' && bytes[3] == 'r');
    request.opcode = IORING_OP_WRITE;
    Push(request);
    CHECK(io_uring_enter(ring, 1, 1, IORING_ENTER_GETEVENTS, 0, 0) == 1);
    Pop(91, 4);
    CHECK(read(ends[1], bytes, 4) == 4 && bytes[1] == 'a');
    CHECK(!close(ends[0]) && !close(ends[1]));
    int               timer = timerfd_create(CLOCK_MONOTONIC, 0);
    struct itimerspec spec  = {
        .it_value = {0, 5000000}
    };
    uint64_t ticks = 0;
    CHECK(timer >= 0 && !timerfd_settime(timer, 0, &spec, 0));
    Push((struct io_uring_sqe){
        .opcode    = IORING_OP_READ,
        .fd        = timer,
        .addr      = (uintptr_t)&ticks,
        .len       = 8,
        .user_data = 93});
    CHECK(io_uring_enter(ring, 1, 1, IORING_ENTER_GETEVENTS, 0, 0) == 1);
    Pop(93, 8);
    CHECK(ticks == 1 && !close(timer));
}

/*
 * All three areas cross physical page boundaries, including the last SQ index.
 */
static void CheckLargeRing(void) {
    layout = (struct io_uring_params){.flags = IORING_SETUP_CQSIZE, .cq_entries = 64};
    CHECK(io_uring_setup(1024, &layout) == -1 && errno == EINVAL);
    layout.cq_entries = 1024;
    ring              = io_uring_setup(1001, &layout);
    CHECK(ring >= 0 && layout.sq_entries == 1024 && layout.cq_entries == 1024);
    const int prot = PROT_READ | PROT_WRITE;
    sq             = mmap(0, 8192, prot, MAP_SHARED, ring, IORING_OFF_SQ_RING);
    cq             = mmap(0, 20480, prot, MAP_SHARED, ring, IORING_OFF_CQ_RING);
    requests       = mmap(0, 65536, prot, MAP_SHARED, ring, IORING_OFF_SQES);
    CHECK(sq != MAP_FAILED && cq != MAP_FAILED && requests != MAP_FAILED);
    tail = head = 0;
    for (unsigned batch = 0; batch < 3; batch++) {
        for (unsigned i = 0; i < 1024; i++) {
            Push((struct io_uring_sqe){.opcode = IORING_OP_NOP, .user_data = batch * 1024 + i});
        }
        CHECK(io_uring_enter(ring, 1024, 1024, IORING_ENTER_GETEVENTS, 0, 0) == 1024);
        for (unsigned i = 0; i < 1024; i++) {
            Pop(batch * 1024 + i, 0);
        }
    }
    CHECK(!close(ring) && !munmap(sq, 8192) && !munmap(cq, 20480) && !munmap(requests, 65536));
}

/*
 * Fill both halves of the largest CQ, retaining every completion until the end.
 */
static void CheckMaximumRing(void) {
    layout = (struct io_uring_params){0};
    CHECK(io_uring_setup(32769, &layout) == -1 && errno == EINVAL);
    layout.flags = IORING_SETUP_CLAMP;
    ring         = io_uring_setup(32769, &layout);
    CHECK(ring >= 0 && layout.sq_entries == 32768 && layout.cq_entries == 65536);
    const size_t sqBytes = layout.sq_off.array + layout.sq_entries * sizeof(unsigned);
    const size_t cqBytes = layout.cq_off.cqes + layout.cq_entries * sizeof(struct io_uring_cqe);
    const size_t requestBytes = layout.sq_entries * sizeof(*requests);
    const int    prot         = PROT_READ | PROT_WRITE;
    sq                        = mmap(0, sqBytes, prot, MAP_SHARED, ring, IORING_OFF_SQ_RING);
    cq                        = mmap(0, cqBytes, prot, MAP_SHARED, ring, IORING_OFF_CQ_RING);
    requests                  = mmap(0, requestBytes, prot, MAP_SHARED, ring, IORING_OFF_SQES);
    CHECK(sq != MAP_FAILED && cq != MAP_FAILED && requests != MAP_FAILED);
    tail = head = 0;
    for (unsigned batch = 0; batch < 2; ++batch) {
        for (unsigned i = 0; i < layout.sq_entries; ++i) {
            Push((struct io_uring_sqe){.opcode = IORING_OP_NOP, .user_data = tail});
        }
        CHECK(io_uring_enter(ring, 32768, 0, 0, 0, 0) == 32768);
    }
    Push((struct io_uring_sqe){.opcode = IORING_OP_NOP, .user_data = tail});
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == -1 && errno == EBUSY);
    for (unsigned i = 0; i < layout.cq_entries; ++i) {
        Pop(i, 0);
    }
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    Pop(65536, 0);
    CHECK(
        !close(ring) && !munmap(sq, sqBytes) && !munmap(cq, cqBytes) &&
        !munmap(requests, requestBytes));
}

/*
 * A waiting head must own its successor snapshots and all reserved CQ slots.
 */
static void CheckChains(void) {
    int       gate = eventfd(0, 0), out = eventfd(0, EFD_NONBLOCK);
    eventfd_t value = 0;
    CHECK(gate >= 0 && out >= 0);
    struct io_uring_sqe first = {
        .opcode    = IORING_OP_READ,
        .fd        = gate,
        .flags     = IOSQE_IO_LINK,
        .addr      = (uintptr_t)&value,
        .len       = 8,
        .user_data = 410};
    struct io_uring_sqe second = {
        .opcode    = IORING_OP_WRITE,
        .fd        = out,
        .flags     = IOSQE_IO_LINK,
        .addr      = (uintptr_t)&value,
        .len       = 8,
        .user_data = 411};
    struct io_uring_sqe last = {.opcode = IORING_OP_NOP, .user_data = 412};
    Push(first);
    Push(second);
    Push(last);
    CHECK(io_uring_enter(ring, 3, 0, 0, 0, 0) == 3);
    CHECK(*(unsigned*)(cq + layout.cq_off.tail) == head);
    for (unsigned i = 0; i < 4; ++i) {
        requests[i] = (struct io_uring_sqe){.opcode = 255};
    }
    CHECK(!eventfd_write(gate, 19));
    Pop(410, 8);
    Pop(411, 8);
    Pop(412, 0);
    CHECK(!eventfd_read(out, &value) && value == 19);
    Push(first);
    Push(second);
    Push(last);
    Push((struct io_uring_sqe){.opcode = IORING_OP_ASYNC_CANCEL, .addr = 410, .user_data = 413});
    CHECK(io_uring_enter(ring, 4, 0, 0, 0, 0) == 4);
    Pop(410, -ECANCELED);
    Pop(411, -ECANCELED);
    Pop(412, -ECANCELED);
    Pop(413, 0);
    Push(first);
    Push(second);
    Push(last);
    CHECK(io_uring_enter(ring, 3, 0, 0, 0, 0) == 3);
    CHECK(!close(out) && eventfd(0, EFD_NONBLOCK) == out && !eventfd_write(gate, 13));
    Pop(410, 8);
    Pop(411, -EBADF);
    Pop(412, -ECANCELED);
    CHECK(eventfd_read(out, &value) == -1 && errno == EAGAIN);
    first.fd    = -1;
    first.flags = IOSQE_IO_HARDLINK;
    Push(first);
    Push(last);
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == 2);
    Pop(410, -EBADF);
    Pop(412, 0);
    CHECK(!close(out) && !close(gate));

    /*
     * With one remaining CQ slot the head must have no visible side effect.
     */
    for (unsigned i = 0; i < 7; ++i) {
        Push(last);
        CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    }
    first.opcode = IORING_OP_NOP;
    first.flags  = IOSQE_IO_LINK;
    Push(first);
    Push(last);
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == -1 && errno == EBUSY);
    CHECK(*(unsigned*)(sq + layout.sq_off.head) == tail - 2);
    for (unsigned i = 0; i < 7; ++i) {
        Pop(412, 0);
    }
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == 2);
    Pop(410, 0);
    Pop(412, 0);
}

/*
 * Fixed transfers, including a range crossing both a page and a pin chunk.
 */
static void CheckFixed(void) {
    const size_t   bytes = 18 * 4096;
    unsigned char* data =
        mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(data != MAP_FAILED);
    struct iovec ranges[] = {
        {data + 1, bytes - 2},
        {(void*)1,        64}
    };
    CHECK(io_uring_register(ring, IORING_REGISTER_BUFFERS, ranges, 2) == -1 && errno == EFAULT);
    ranges[1] = (struct iovec){data + 256, 16};
    CHECK(!io_uring_register(ring, IORING_REGISTER_BUFFERS, ranges, 2));
    CHECK(io_uring_register(ring, IORING_REGISTER_BUFFERS, ranges, 2) == -1 && errno == EBUSY);
    ranges[0].iov_len = 1;
    int pipes[2];
    CHECK(!pipe(pipes));
    unsigned char* crossing  = data + 65534;
    crossing[0]              = 'A';
    crossing[3]              = 'D';
    struct io_uring_sqe send = {
        .opcode    = IORING_OP_WRITE_FIXED,
        .fd        = pipes[1],
        .flags     = IOSQE_IO_LINK,
        .addr      = (uintptr_t)crossing,
        .len       = 4,
        .user_data = 420};
    struct io_uring_sqe recv = {
        .opcode    = IORING_OP_READ_FIXED,
        .fd        = pipes[0],
        .addr      = (uintptr_t)data + 258,
        .len       = 4,
        .buf_index = 1,
        .user_data = 421};
    Push(send);
    Push(recv);
    CHECK(io_uring_enter(ring, 2, 2, IORING_ENTER_GETEVENTS, 0, 0) == 2);
    Pop(420, 4);
    Pop(421, 4);
    CHECK(data[258] == 'A' && data[261] == 'D');
    send.addr = (uintptr_t)data + bytes - 4;
    Push(send);
    Push(recv);
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == 2);
    Pop(420, -EFAULT);
    Pop(421, -ECANCELED);
    recv.flags = IOSQE_IO_LINK;
    Push(recv);
    Push((struct io_uring_sqe){.opcode = IORING_OP_NOP, .user_data = 422});
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == 2);
    CHECK(io_uring_register(ring, IORING_UNREGISTER_BUFFERS, 0, 0) == -1 && errno == EBUSY);
    CHECK(write(pipes[1], "ok", 2) == 2);
    Pop(421, 2);
    Pop(422, -ECANCELED);
    CHECK(data[258] == 'o' && data[259] == 'k');
    recv.flags = 0;
    Push(recv);
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    CHECK(!munmap(data, bytes));
    unsigned char* fresh =
        mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(fresh != MAP_FAILED && fresh == data);
    fresh[258] = 'z';
    CHECK(write(pipes[1], "drop", 4) == 4);
    Pop(421, -EFAULT);
    CHECK(fresh[258] == 'z' && read(pipes[0], fresh, 4) == 4 && fresh[0] == 'd');
    CHECK(!io_uring_register(ring, IORING_UNREGISTER_BUFFERS, 0, 0));
    CHECK(!close(pipes[0]) && !close(pipes[1]) && !munmap(fresh, bytes));

    /*
     * A child registration dies with its address space, even if the ring survives.
     */
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        unsigned char      value = 1;
        const struct iovec span  = {&value, 1};
        CHECK(!io_uring_register(ring, IORING_REGISTER_BUFFERS, &span, 1));
        _exit(0);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child && !status);
    const struct iovec span = {&status, sizeof(status)};
    CHECK(!io_uring_register(ring, IORING_REGISTER_BUFFERS, &span, 1));
    int alias = dup(ring);
    CHECK(alias >= 0 && !io_uring_register(alias, IORING_UNREGISTER_BUFFERS, 0, 0));
    CHECK(!close(alias));
}

/*
 * Registration owns the open counter across FD reuse, with one credit per CQE.
 */
static void CheckCounter(void) {
    int fd = eventfd(0, EFD_NONBLOCK), alias = dup(fd);
    CHECK(fd >= 0 && alias >= 0);
    CHECK(io_uring_register(ring, IORING_REGISTER_EVENTFD, &ring, 1) < 0 && errno == EINVAL);
    CHECK(io_uring_register(ring, IORING_REGISTER_EVENTFD, 0, 1) < 0 && errno == EFAULT);
    CHECK(!io_uring_register(ring, IORING_REGISTER_EVENTFD, &fd, 1));
    CHECK(io_uring_register(ring, IORING_REGISTER_EVENTFD, &fd, 1) < 0 && errno == EBUSY);
    CHECK(!close(fd) && eventfd(0, EFD_NONBLOCK) == fd);
    Push((struct io_uring_sqe){.opcode = IORING_OP_NOP, .user_data = 730});
    Push((struct io_uring_sqe){.opcode = IORING_OP_READ, .fd = -1, .user_data = 731});
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == 2);
    eventfd_t value;
    CHECK(!eventfd_read(alias, &value) && value == 2);
    CHECK(eventfd_read(fd, &value) < 0 && errno == EAGAIN);
    Pop(730, 0);
    Pop(731, -EBADF);
    CHECK(!eventfd_write(alias, UINT64_MAX - 1));
    Push((struct io_uring_sqe){.user_data = 732});
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    Pop(732, 0);
    struct pollfd poller = {alias, POLLIN, 0};
    CHECK(poll(&poller, 1, 0) == 1 && (poller.revents & POLLERR));
    CHECK(!eventfd_read(alias, &value) && value == UINT64_MAX);
    CHECK(!io_uring_register(ring, IORING_UNREGISTER_EVENTFD, 0, 0));
    CHECK(io_uring_register(ring, IORING_UNREGISTER_EVENTFD, 0, 0) < 0 && errno == ENOENT);
    Push((struct io_uring_sqe){.user_data = 733});
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    Pop(733, 0);
    CHECK(eventfd_read(alias, &value) < 0 && errno == EAGAIN);
    CHECK(!close(fd) && !close(alias));
}

void CheckRings(int large) {
    tail = head = 0;
    layout      = (struct io_uring_params){0};
    CHECK(io_uring_setup(0, &layout) == -1 && errno == EINVAL);
    layout.flags = 1;
    CHECK(io_uring_setup(3, &layout) == -1 && errno == EINVAL);
    layout.flags = 0;
    ring         = io_uring_setup(3, &layout);
    CHECK(ring >= 0 && layout.sq_entries == 4 && layout.cq_entries == 8);
    CHECK(fcntl(ring, F_GETFD) == FD_CLOEXEC);
    CHECK(mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ring, 4096) == MAP_FAILED);
    sq       = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_SQ_RING);
    cq       = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_CQ_RING);
    requests = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_SQES);
    CHECK(sq != MAP_FAILED && cq != MAP_FAILED && requests != MAP_FAILED);
    CHECK(*(unsigned*)(sq + layout.sq_off.ring_mask) == 3);
    CHECK(*(unsigned*)(cq + layout.cq_off.ring_mask) == 7);
    for (unsigned i = 0; i < 8; ++i) {
        Push((struct io_uring_sqe){.opcode = IORING_OP_NOP, .user_data = 100 + i});
        CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    }
    Push((struct io_uring_sqe){.opcode = 254, .user_data = 108});
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == -1 && errno == EBUSY);
    for (unsigned i = 0; i < 8; ++i) {
        Pop(100 + i, 0);
    }
    CHECK(io_uring_enter(ring, 1, 1, IORING_ENTER_GETEVENTS, 0, 0) == 1);
    Pop(108, -ENOTSUP);
    int  file      = open("/ring-test", O_RDWR | O_CREAT | O_TRUNC, 0600);
    char output[5] = {0};
    CHECK(file >= 0);
    Push((struct io_uring_sqe){
        .opcode    = IORING_OP_WRITE,
        .fd        = file,
        .addr      = (uintptr_t)"data",
        .len       = 4,
        .user_data = 1});
    Push((struct io_uring_sqe){
        .opcode = IORING_OP_READ, .fd = file, .addr = (uintptr_t)output, .len = 4, .user_data = 2});
    Push((struct io_uring_sqe){.opcode = IORING_OP_FSYNC, .fd = file, .user_data = 3});
    Push((struct io_uring_sqe){.opcode = IORING_OP_READ, .fd = -1, .user_data = 4});
    CHECK(io_uring_enter(ring, 4, 4, IORING_ENTER_GETEVENTS, 0, 0) == 4);
    Pop(1, 4);
    Pop(2, 4);
    Pop(3, 0);
    Pop(4, -EBADF);
    CHECK(output[0] == 'd' && output[3] == 'a' && !close(file) && !unlink("/ring-test"));
    int                counter = eventfd(0, 0);
    int                set     = epoll_create1(0);
    struct epoll_event watch   = {.events = EPOLLIN}, event;
    CHECK(counter >= 0 && set >= 0 && !epoll_ctl(set, EPOLL_CTL_ADD, ring, &watch));
    struct io_uring_sqe poll = {
        .opcode = IORING_OP_POLL_ADD, .fd = counter, .poll_events = POLLIN, .user_data = 19};
    Push(poll);
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1 && !epoll_wait(set, &event, 1, 0));
    CHECK(!eventfd_write(counter, 9) && epoll_wait(set, &event, 1, 200) == 1);
    Pop(19, POLLIN);
    eventfd_t value;
    CHECK(!eventfd_read(counter, &value) && value == 9);
    Push(poll);
    Push((struct io_uring_sqe){.opcode = IORING_OP_POLL_REMOVE, .addr = 19, .user_data = 20});
    CHECK(io_uring_enter(ring, 2, 0, 0, 0, 0) == 2);
    Pop(19, -ECANCELED);
    Pop(20, 0);
    Push(poll);
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1 && !close(counter));
    Pop(19, -ECANCELED);
    int               timer = timerfd_create(CLOCK_MONOTONIC, 0);
    struct itimerspec spec  = {
        .it_value = {0, 5000000}
    };
    CHECK(timer >= 0 && !timerfd_settime(timer, 0, &spec, 0));
    poll.fd = timer;
    Push(poll);
    CHECK(io_uring_enter(ring, 1, 1, IORING_ENTER_GETEVENTS, 0, 0) == 1);
    Pop(19, POLLIN);
    int             input = kqueue(), sink = kqueue();
    struct kevent   change, event_out;
    struct timespec wait = {1, 0}, immediate = {0};
    CHECK(input >= 0 && sink >= 0);
    EV_SET(&change, ring, EVFILT_READ, EV_ADD, 0, 0, 0);
    CHECK(!kevent(sink, &change, 1, 0, 0, 0));
    poll.fd = input;
    Push(poll);
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    EV_SET(&change, 42, EVFILT_TIMER, EV_ADD | EV_ONESHOT, 0, 5, 0);
    CHECK(!kevent(input, &change, 1, 0, 0, 0));
    CHECK(kevent(sink, 0, 0, &event_out, 1, &wait) == 1 && event_out.ident == (uintptr_t)ring);
    Pop(19, POLLIN);
    CHECK(!kevent(sink, 0, 0, &event_out, 1, &immediate));
    CHECK(kevent(input, 0, 0, &event_out, 1, &immediate) == 1 && event_out.ident == 42);
    CHECK(!close(input) && !close(sink));
    CheckCounter();
    CheckFixed();
    CheckChains();
    CheckDeferred();
    CheckSharedSource();
    CheckOwnerExit();
    CheckDependentIo();
    CheckWaitClose();
    CheckPeriodicMinimum();
    CHECK(!close(timer) && !close(set) && !close(ring));
    CHECK(*(unsigned*)(sq + layout.sq_off.head) == tail);
    CHECK(!munmap(sq, 4096) && !munmap(cq, 4096) && !munmap(requests, 4096));
    CheckLargeRing();
    if (large) {
        CheckMaximumRing();
    }
}

/*
 * Establish a ring before exhausting the remaining physical frames.
 */
void StartPressureRing(void) {
    layout = (struct io_uring_params){0};
    ring   = io_uring_setup(2, &layout);
    CHECK(ring >= 0);
    sq       = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_SQ_RING);
    cq       = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_CQ_RING);
    requests = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_SQES);
    CHECK(sq != MAP_FAILED && cq != MAP_FAILED && requests != MAP_FAILED);
    tail = head = 0;
}

void CheckPressureRing(int fd, int expected) {
    unsigned char      byte = 1;
    const struct iovec span = {&byte, 1};
    if (expected) {
        CHECK(io_uring_register(ring, IORING_REGISTER_BUFFERS, &span, 1) == -1 && errno == ENOMEM);
    } else {
        CHECK(!io_uring_register(ring, IORING_REGISTER_BUFFERS, &span, 1));

        /*
         * Closing the last alias below also needs to unpin the stack page.
         */
    }
    Push((struct io_uring_sqe){
        .opcode = IORING_OP_POLL_ADD, .fd = fd, .poll_events = POLLIN, .user_data = 330});
    CHECK(io_uring_enter(ring, 1, 0, 0, 0, 0) == 1);
    if (!expected) {
        CHECK(*(unsigned*)(cq + layout.cq_off.tail) == head);
        CHECK(!close(ring));
        CHECK(!munmap(sq, 4096) && !munmap(cq, 4096) && !munmap(requests, 4096));
    } else {
        Pop(330, expected);
    }
}
