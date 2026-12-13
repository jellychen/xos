/**
 * @file ring-bench.c
 * @brief Compare a single active poll with and without unrelated one-shot requests.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/poll.h"
#include "user/include/fcntl.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/mman.h"
#include "user/include/unistd.h"
#else
#define _GNU_SOURCE
#include <poll.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "user/include/sys/io_uring.h"

enum {
    kIdle = 256
};
static struct io_uring_params layout;
static unsigned char *        sq, *cq;
static struct io_uring_sqe*   submissions;
static unsigned               tail, head;
static int                    ring, active;
static int                    idle[kIdle];

static void Enter(unsigned submit, unsigned wait) {
    unsigned flags = wait ? IORING_ENTER_GETEVENTS : 0;
#ifdef MINIOS_NATIVE_POSIX
    long result = io_uring_enter(ring, submit, wait, flags, 0, 0);
#else
    long result = syscall(SYS_io_uring_enter, ring, submit, wait, flags, 0, 0);
#endif
    if (result != submit) {
        _exit(28);
    }
}

static void Poll(int fd) {
    unsigned slot     = tail % layout.sq_entries;
    submissions[slot] = (struct io_uring_sqe){
        .opcode = IORING_OP_POLL_ADD, .fd = fd, .poll_events = POLLIN, .user_data = tail};
    ((unsigned*)(sq + layout.sq_off.array))[slot] = slot;
    __atomic_store_n((unsigned*)(sq + layout.sq_off.tail), ++tail, __ATOMIC_RELEASE);
}

static void Consume(int fd, unsigned tag) {
    Enter(0, 1);
    unsigned published = __atomic_load_n((unsigned*)(cq + layout.cq_off.tail), __ATOMIC_ACQUIRE);
    if (published != head + 1) {
        _exit(29);
    }
    struct io_uring_cqe* records = (struct io_uring_cqe*)(cq + layout.cq_off.cqes);
    struct io_uring_cqe  result  = records[head % layout.cq_entries];
    eventfd_t            value;
    if (result.user_data != tag || result.res < 0 || !(result.res & POLLIN) || result.flags ||
        eventfd_read(fd, &value) || value != 1) {
        _exit(30);
    }
    __atomic_store_n((unsigned*)(cq + layout.cq_off.head), ++head, __ATOMIC_RELEASE);
}

static void* Map(size_t length, unsigned offset) {
    void* area = mmap(0, length, PROT_READ | PROT_WRITE, MAP_SHARED, ring, offset);
    if (area == MAP_FAILED) {
        _exit(31);
    }
    return area;
}

static size_t sqSize, cqSize, submissionSize;

static void OpenRing(void) {
#ifdef MINIOS_NATIVE_POSIX
    ring = io_uring_setup(kIdle, &layout);
#else
    ring = syscall(SYS_io_uring_setup, kIdle, &layout);
#endif
    active = eventfd(0, EFD_NONBLOCK);
    if (ring < 0 || active < 0 || layout.sq_entries < kIdle || layout.cq_entries <= kIdle) {
        _exit(32);
    }
    sqSize         = layout.sq_off.array + layout.sq_entries * sizeof(unsigned);
    cqSize         = layout.cq_off.cqes + layout.cq_entries * sizeof(struct io_uring_cqe);
    submissionSize = layout.sq_entries * sizeof(*submissions);
    if (layout.features & 1u) {
        /*
         * IORING_FEAT_SINGLE_MMAP shares the SQ and CQ control pages.
         */
        sqSize = sqSize < cqSize ? cqSize : sqSize;
        cq = sq = Map(sqSize, IORING_OFF_SQ_RING);
    } else {
        sq = Map(sqSize, IORING_OFF_SQ_RING);
        cq = Map(cqSize, IORING_OFF_CQ_RING);
    }
    submissions = Map(submissionSize, IORING_OFF_SQES);
}

static void ActivePoll(void) {
    unsigned tag = tail;
    Poll(active);
    Enter(1, 0);
    if (eventfd_write(active, 1)) {
        _exit(33);
    }
    Consume(active, tag);
}

/*
 * Verify each dormant subscription outside the measured batches, in reverse order.
 */
void MeasureRing(void (*measure)(const char*, void (*)(void))) {
    OpenRing();
    measure("ring-poll", ActivePoll);
    const unsigned first = tail;
    for (int i = 0; i < kIdle; ++i) {
        idle[i] = eventfd(0, EFD_NONBLOCK);
        if (idle[i] < 0) {
            _exit(34);
        }
        Poll(idle[i]);
    }
    Enter(kIdle, 0);
    measure("ring-poll-256", ActivePoll);
    for (int i = kIdle; i-- > 0;) {
        if (eventfd_write(idle[i], 1)) {
            _exit(35);
        }
        Consume(idle[i], first + i);
        if (close(idle[i])) {
            _exit(36);
        }
    }
    if (close(active) || close(ring) || munmap(sq, sqSize) || (cq != sq && munmap(cq, cqSize)) ||
        munmap(submissions, submissionSize)) {
        _exit(37);
    }
}

/*
 * Reuse one registration across batches, with one observable write per pair.
 */
static int            file;
static unsigned char* memory;
static unsigned char  sequence;
static int            endpoints[2], channel[2];

static void Register(unsigned opcode, const void* vectors, unsigned count) {
#ifdef MINIOS_NATIVE_POSIX
    int result = io_uring_register(ring, opcode, vectors, count);
#else
    long result = syscall(SYS_io_uring_register, ring, opcode, vectors, count);
#endif
    if (result) {
        _exit(125);
    }
}

/*
 * Include publication, event counter consumption and completion validation.
 */
static void NotifyCounter(void) {
    const unsigned index = tail % layout.sq_entries;
    submissions[index]   = (struct io_uring_sqe){.opcode = IORING_OP_NOP, .user_data = tail};
    ((unsigned*)(sq + layout.sq_off.array))[index] = index;
    __atomic_store_n((unsigned*)(sq + layout.sq_off.tail), ++tail, __ATOMIC_RELEASE);
    Enter(1, 1);
    eventfd_t value;
    if (eventfd_read(active, &value) || value != 1 ||
        __atomic_load_n((unsigned*)(cq + layout.cq_off.tail), __ATOMIC_ACQUIRE) != head + 1) {
        _exit(134);
    }
    struct io_uring_cqe*      records = (struct io_uring_cqe*)(cq + layout.cq_off.cqes);
    const struct io_uring_cqe record  = records[head % layout.cq_entries];
    if (record.user_data != head || record.res || record.flags) {
        _exit(135);
    }
    __atomic_store_n((unsigned*)(cq + layout.cq_off.head), ++head, __ATOMIC_RELEASE);
}

static void FixedPair(void) {
    const unsigned first = tail;
    memory[0]            = ++sequence;
    memory[63]           = (unsigned char)~sequence;
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned slot = tail % layout.sq_entries;
        submissions[slot]   = (struct io_uring_sqe){
            .opcode    = i ? IORING_OP_READ_FIXED : IORING_OP_WRITE_FIXED,
            .fd        = file,
            .flags     = i ? 0 : IOSQE_IO_LINK,
            .off       = 0,
            .addr      = (uintptr_t)(memory + i * 64),
            .len       = 64,
            .buf_index = i,
            .user_data = tail};
        ((unsigned*)(sq + layout.sq_off.array))[slot] = slot;
        ++tail;
    }
    __atomic_store_n((unsigned*)(sq + layout.sq_off.tail), tail, __ATOMIC_RELEASE);
    Enter(2, 2);
    unsigned published = __atomic_load_n((unsigned*)(cq + layout.cq_off.tail), __ATOMIC_ACQUIRE);
    struct io_uring_cqe* records = (struct io_uring_cqe*)(cq + layout.cq_off.cqes);
    if (published != head + 2) {
        _exit(126);
    }
    for (unsigned i = 0; i < 2; ++i) {
        struct io_uring_cqe record = records[head++ % layout.cq_entries];
        if (record.user_data != first + i || record.res != 64 || record.flags) {
            _exit(127);
        }
    }
    for (unsigned i = 0; i < 64; ++i) {
        if (memory[i] != memory[64 + i]) {
            _exit(128);
        }
    }
    __atomic_store_n((unsigned*)(cq + layout.cq_off.head), head, __ATOMIC_RELEASE);
}

/*
 * Pipe to stream and back. Include both user copies and verify every byte.
 */
static void SplicePage(void) {
    memory[0]    = ++sequence;
    memory[4095] = (unsigned char)~sequence;
    if (write(channel[1], memory, 4096) != 4096 ||
        splice(channel[0], 0, endpoints[0], 0, 4096, SPLICE_F_MOVE) != 4096 ||
        splice(endpoints[1], 0, channel[1], 0, 4096, SPLICE_F_MOVE) != 4096 ||
        read(channel[0], memory + 4096, 4096) != 4096) {
        _exit(129);
    }
    for (unsigned i = 0; i < 4096; ++i) {
        if (memory[i] != memory[4096 + i]) {
            _exit(130);
        }
    }
}

void MeasureFixedRing(void (*measure)(const char*, void (*)(void), unsigned, unsigned)) {
    tail = head = 0;
    layout      = (struct io_uring_params){0};
    OpenRing();
    file   = open("/fixed.io", O_CREAT | O_RDWR | O_TRUNC, 0600);
    memory = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (file < 0 || memory == MAP_FAILED) {
        _exit(131);
    }
    const struct iovec vectors[] = {
        {     memory, 64},
        {memory + 64, 64}
    };
    Register(IORING_REGISTER_BUFFERS, vectors, 2);
    FixedPair();
    measure("ring-fixed-link", FixedPair, 64, 64);
    Register(IORING_UNREGISTER_BUFFERS, 0, 0);
    Register(IORING_REGISTER_EVENTFD, &active, 1);
    NotifyCounter();
    measure("ring-notify", NotifyCounter, 256, 256);
    Register(IORING_UNREGISTER_EVENTFD, 0, 0);
    if (close(file) || unlink("/fixed.io") || close(active) || close(ring) || munmap(sq, sqSize) ||
        (cq != sq && munmap(cq, cqSize)) || munmap(submissions, submissionSize) ||
        socketpair(AF_UNIX, SOCK_STREAM, 0, endpoints) || pipe(channel)) {
        _exit(132);
    }
    SplicePage();
    measure("splice-stream-page", SplicePage, 64, 64);
    if (close(endpoints[0]) || close(endpoints[1]) || close(channel[0]) || close(channel[1]) ||
        munmap(memory, 8192)) {
        _exit(133);
    }
}
