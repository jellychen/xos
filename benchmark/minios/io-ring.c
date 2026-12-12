/* Exercise the queue ABI by publishing SQ indices and consuming mapped CQ records. */
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/event.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/io_uring.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/timerfd.h"
#include "user/include/unistd.h"

static void Fail(unsigned line) {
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

/* All three areas cross physical page boundaries, including the last SQ index. */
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

void CheckRings(void) {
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
    CheckDeferred();
    CHECK(!close(timer) && !close(set) && !close(ring));
    CHECK(*(unsigned*)(sq + layout.sq_off.head) == tail);
    CHECK(!munmap(sq, 4096) && !munmap(cq, 4096) && !munmap(requests, 4096));
    CheckLargeRing();
}
