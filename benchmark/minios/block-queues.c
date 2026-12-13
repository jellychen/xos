/**
 * @file block-queues.c
 * @brief Two mapped rings share an event counter while a disk reorders independent reads.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/io_uring.h"
#include "user/include/sys/mman.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#define CHECK(condition)     \
    do {                     \
        if (!(condition))    \
            _exit(__LINE__); \
    } while (0)

enum {
    kDepth  = 16,
    kSize   = 512,
    kRounds = 32
};

struct Channel {
    /**
     * @brief Ring descriptor for this channel.
     */
    int fd;

    /**
     * @brief Kernel-provided queue offsets and capacities.
     */
    struct io_uring_params layout;

    /**
     * @brief Mapped submission queue.
     */
    unsigned char* sq;

    /**
     * @brief Mapped completion queue.
     */
    unsigned char* cq;

    /**
     * @brief Mapped array of operations submitted to the device.
     */
    struct io_uring_sqe* entries;

    /**
     * @brief Next completion to consume.
     */
    unsigned head;

    /**
     * @brief Next submission to publish.
     */
    unsigned tail;

    /**
     * @brief Independent data buffers indexed by request slot.
     */
    unsigned char data[kDepth][kSize];
};

static struct Channel channels[2];
static unsigned char  original[4096];
static int            file, counter;

static void Open(struct Channel* channel) {
    channel->fd = io_uring_setup(kDepth, &channel->layout);
    CHECK(channel->fd >= 0);
    channel->sq =
        mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, channel->fd, IORING_OFF_SQ_RING);
    channel->cq =
        mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, channel->fd, IORING_OFF_CQ_RING);
    channel->entries =
        mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, channel->fd, IORING_OFF_SQES);
    CHECK(channel->entries != MAP_FAILED && channel->cq != MAP_FAILED && channel->sq != MAP_FAILED);
    CHECK(!io_uring_register(channel->fd, IORING_REGISTER_EVENTFD, &counter, 1));
}

static void Push(struct Channel* channel, struct io_uring_sqe entry) {
    unsigned index                                                   = channel->tail % kDepth;
    channel->entries[index]                                          = entry;
    ((unsigned*)(channel->sq + channel->layout.sq_off.array))[index] = index;
    __atomic_store_n(
        (unsigned*)(channel->sq + channel->layout.sq_off.tail), ++channel->tail, __ATOMIC_RELEASE);
}

static struct io_uring_cqe Pop(struct Channel* channel) {
    unsigned tail =
        __atomic_load_n((unsigned*)(channel->cq + channel->layout.cq_off.tail), __ATOMIC_ACQUIRE);
    CHECK(channel->head != tail);
    struct io_uring_cqe* items = (void*)(channel->cq + channel->layout.cq_off.cqes);
    struct io_uring_cqe  item  = items[channel->head % channel->layout.cq_entries];
    CHECK(!item.flags);
    __atomic_store_n(
        (unsigned*)(channel->cq + channel->layout.cq_off.head), ++channel->head, __ATOMIC_RELEASE);
    return item;
}

static void CheckErrors(void) {
    struct Channel*     ch     = channels;
    struct io_uring_sqe readOp = {
        .opcode    = MINIOS_OP_READ_SNAPSHOT,
        .fd        = file,
        .addr      = (uintptr_t)ch->data[0],
        .len       = kSize,
        .user_data = 90};
    Push(ch, readOp);
    CHECK(io_uring_enter(ch->fd, 1, 1, IORING_ENTER_GETEVENTS, 0, 0) == 1);
    CHECK(Pop(ch).res == -EBUSY && !fsync(file));
    ch->data[0][0] = 99;
    Push(ch, readOp);
    Push(ch, (struct io_uring_sqe){.opcode = IORING_OP_ASYNC_CANCEL, .addr = 90});
    readOp.off = sizeof(original);
    Push(ch, readOp);
    readOp.off   = 0;
    readOp.addr  = 0;
    readOp.flags = IOSQE_IO_LINK;
    Push(ch, readOp);
    Push(ch, (struct io_uring_sqe){.opcode = IORING_OP_NOP});
    CHECK(io_uring_enter(ch->fd, 5, 5, IORING_ENTER_GETEVENTS, 0, 0) == 5);
    CHECK(Pop(ch).res == -ECANCELED && Pop(ch).res == 0 && Pop(ch).res == -EINVAL);
    CHECK(Pop(ch).res == -EFAULT && Pop(ch).res == -ECANCELED);
    eventfd_t value;
    CHECK(!eventfd_read(counter, &value) && value == 6 && ch->data[0][0] == 99);
}

/*
 * Interleave a foreground snapshot commit and a backlog on the primary queue.
 */
static void CheckCommit(void) {
    struct Channel* ch = channels;
    for (unsigned i = 0; i < 8; ++i) {
        ch->data[i][0] = 99;
        Push(
            ch,
            (struct io_uring_sqe){
                .opcode    = MINIOS_OP_READ_SNAPSHOT,
                .fd        = file,
                .addr      = (uintptr_t)ch->data[i],
                .len       = kSize,
                .user_data = i});
    }
    unsigned char replacement = 42;
    Push(
        ch,
        (struct io_uring_sqe){
            .opcode    = IORING_OP_WRITE,
            .fd        = file,
            .addr      = (uintptr_t)&replacement,
            .len       = 1,
            .user_data = 8});
    Push(ch, (struct io_uring_sqe){.opcode = IORING_OP_FSYNC, .fd = file, .user_data = 9});
    CHECK(io_uring_enter(ch->fd, 10, 10, IORING_ENTER_GETEVENTS, 0, 0) == 10);
    CHECK(Pop(ch).res == 1 && Pop(ch).res == 0);
    unsigned seen = 0;
    for (unsigned i = 0; i < 8; ++i) {
        const struct io_uring_cqe item = Pop(ch);
        CHECK(item.user_data < 8 && item.res == -EIO && ch->data[item.user_data][0] == 99);
        seen |= 1u << item.user_data;
    }
    eventfd_t count;
    CHECK(seen == 255 && !eventfd_read(counter, &count) && count == 10);
    CHECK(pwrite(file, original, 1, 0) == 1 && !fsync(file));
}

/*
 * Exhaust the page pool both before and after traffic, including a partial allocation.
 */
static unsigned CheckPressure(void) {
    static void* pages[512];
    unsigned     count = 0;
    while (count < 512) {
        void* page = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        pages[count++] = page;
    }
    CHECK(count > 2 && count < 512 && errno == ENOMEM);
    struct Channel* ch = channels;
    for (unsigned i = 0; i < 2; ++i) {
        Push(
            ch,
            (struct io_uring_sqe){
                .opcode = MINIOS_OP_READ_SNAPSHOT,
                .fd     = file,
                .addr   = (uintptr_t)ch->data[0],
                .len    = kSize});
        CHECK(io_uring_enter(ch->fd, 1, 1, IORING_ENTER_GETEVENTS, 0, 0) == 1);
        CHECK(Pop(ch).res == -ENOMEM);
        CHECK(!munmap(pages[count - i - 1], 4096));
    }
    for (unsigned i = 0; i < count - 2; ++i) {
        CHECK(!munmap(pages[i], 4096));
    }
    eventfd_t value;
    CHECK(!eventfd_read(counter, &value) && value == 2);
    return count;
}

static unsigned Offset(unsigned tag) {
    return (tag * 233 + 497) % (sizeof(original) - kSize);
}

static void Batch(unsigned round) {
    for (unsigned c = 0; c < 2; ++c) {
        struct Channel* ch = &channels[c];
        for (unsigned i = 0; i < kDepth; ++i) {
            unsigned tag = (round * 2 + c) * kDepth + i;
            Push(
                ch,
                (struct io_uring_sqe){
                    .opcode    = MINIOS_OP_READ_SNAPSHOT,
                    .fd        = file,
                    .off       = Offset(tag),
                    .addr      = (uintptr_t)ch->data[i],
                    .len       = kSize,
                    .user_data = tag});
        }
        CHECK(io_uring_enter(ch->fd, kDepth, 0, 0, 0, 0) == kDepth);
    }
    struct pollfd poller = {counter, POLLIN, 0};
    CHECK(poll(&poller, 1, 1000) == 1 && (poller.revents & POLLIN));
    for (unsigned c = 0; c < 2; ++c) {
        struct Channel* ch = &channels[c];
        CHECK(!io_uring_enter(ch->fd, 0, kDepth, IORING_ENTER_GETEVENTS, 0, 0));
        unsigned seen = 0;
        for (unsigned i = 0; i < kDepth; ++i) {
            struct io_uring_cqe item = Pop(ch);
            CHECK(item.res == kSize && item.user_data / kDepth == round * 2 + c);
            unsigned slot = item.user_data % kDepth;
            CHECK(!(seen & (1u << slot)));
            seen |= 1u << slot;
            unsigned offset = Offset(item.user_data);
            for (unsigned j = 0; j < kSize; ++j) {
                CHECK(ch->data[slot][j] == original[offset + j]);
            }
        }
    }
    eventfd_t count;
    CHECK(!eventfd_read(counter, &count) && count == 2 * kDepth);
}

static uint64_t Now(void) {
    struct timespec value;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &value));
    return value.tv_sec * 1000000000ull + value.tv_nsec;
}

_Noreturn void _start(void) {
    file    = open("/queued", O_RDWR | O_CREAT | O_TRUNC, 0600);
    counter = eventfd(0, EFD_NONBLOCK);
    CHECK(file >= 0 && counter >= 0);
    for (unsigned i = 0; i < sizeof(original); ++i) {
        original[i] = (unsigned char)(i * 31 + (i >> 8));
    }
    CHECK(write(file, original, sizeof(original)) == sizeof(original));
    Open(channels);
    Open(channels + 1);
    CheckErrors();
    CheckCommit();
    Batch(0);
    const unsigned available = CheckPressure();
    for (unsigned i = 0; i < 5; ++i) {
        uint64_t start = Now();
        for (unsigned r = 1; r <= kRounds; ++r) {
            Batch(r + i * kRounds);
        }
        uint64_t elapsed = (Now() - start) / (kRounds * 2 * kDepth);
        char     digits[22];
        unsigned end  = sizeof(digits);
        digits[--end] = '\n';
        do {
            digits[--end] = '0' + elapsed % 10;
            elapsed /= 10;
        } while (elapsed);
        CHECK(write(1, digits + end, sizeof(digits) - end) == (ssize_t)(sizeof(digits) - end));
    }
    CHECK(CheckPressure() == available);
    CHECK(lseek(file, 0, SEEK_CUR) == sizeof(original));
    CHECK(!close(counter) && !close(channels[0].fd) && !close(channels[1].fd) && !close(file));
    _exit(0);
}
