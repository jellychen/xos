/**
 * @file pipe.cc
 * @brief Byte queues with inherited endpoints, EOF and atomic small writes.
 */

#include "process/pipe.h"

#include "abi/file.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "process/io-wait.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

constexpr unsigned kPipes       = 8;
constexpr size_t   kCapacity    = 4096;
constexpr size_t   kAtomicWrite = 512;

class Pipe;

/**
 * @brief Publishes EOF or a broken pipe when an endpoint loses its final descriptor.
 * @param description Endpoint that closed.
 */
void ReleasePipeEnd(OpenDescription& description) noexcept;

/**
 * @brief A shared open description pointing to either end of one pipe.
 */
struct PipeEnd : OpenDescription {
    /**
     * @brief Queue shared by both ends.
     */
    Pipe* pipe_;
    /**
     * @brief Readers or writers blocked directly on this endpoint.
     */
    WaitQueue waiters_;
};

/**
 * @brief Ring storage and endpoint reference counts for one anonymous pipe.
 */
class Pipe {
public:

    /**
     * @brief File description uniquely representing the read end.
     */
    PipeEnd reader_;
    /**
     * @brief File description uniquely representing the write end.
     */
    PipeEnd writer_;
    /**
     * @brief First unread position.
     */
    size_t head_;
    /**
     * @brief Currently queued bytes.
     */
    size_t count_;
    /**
     * @brief Pipe data.
     */
    uint8_t bytes_[kCapacity];

    /**
     * @brief Resets the queue and initializes both unowned endpoints.
     * @param flags Creation-time open flags.
     */
    void Initialize(unsigned flags) noexcept {
        reader_ = {
            {DescriptorKind::PIPE_READ, 0, ReleasePipeEnd, kReadOnly | (flags & kOpenNonblock)},
            this,
            {}
        };
        writer_ = {
            {DescriptorKind::PIPE_WRITE, 0, ReleasePipeEnd, kWriteOnly | (flags & kOpenNonblock)},
            this,
            {}
        };
        head_  = 0;
        count_ = 0;
    }
};

constinit Pipe g_pipes[kPipes]{};

/**
 * @brief Wakes the opposite endpoint and pollers after the final close.
 * @param description Endpoint that closed.
 */
void ReleasePipeEnd(OpenDescription& description) noexcept {
    Pipe&    pipe = *static_cast<PipeEnd&>(description).pipe_;
    PipeEnd& opposite =
        description.kind_ == DescriptorKind::PIPE_READ ? pipe.writer_ : pipe.reader_;
    WakeIoWaiters(opposite.waiters_);
    WakeIoWaiters(MultiplexedIoWaitQueue());
}

}  // namespace

/**
 * @brief Installs two new descriptors, rolling back if either cannot be published.
 * @param process Calling process.
 * @param output User pointer to int[2].
 * @param flags Creation-time open flags.
 * @return Zero or a negative ABI error.
 */
int OpenPipe(Process& process, uintptr_t output, unsigned flags) noexcept {
    if ((flags & ~(kOpenCloseOnExec | kOpenNonblock)) != 0) {
        return -kInvalid;
    }
    int descriptors[2];
    if (!process.space_.PrepareWrite(output, sizeof(descriptors))) {
        return -kFault;
    }
    const unsigned slotFlags = (flags & kOpenCloseOnExec) != 0 ? kCloseOnExec : 0;
    for (Pipe& pipe : g_pipes) {
        if (pipe.reader_.references_ != 0 || pipe.writer_.references_ != 0) {
            continue;
        }
        pipe.Initialize(flags);
        descriptors[0] = ClaimDescriptor(process, pipe.reader_, slotFlags);
        if (descriptors[0] < 0) {
            return descriptors[0];
        }
        descriptors[1] = ClaimDescriptor(process, pipe.writer_, slotFlags);
        if (descriptors[1] < 0) {
            process.descriptors_[descriptors[0]].Reset();
            return descriptors[1];
        }
        static_cast<void>(process.space_.WriteDirect(output, descriptors, sizeof(descriptors)));
        return 0;
    }
    return -kFileLimit;
}

/**
 * @brief Consumes queued bytes only after the complete destination range is validated.
 * @param process Caller and destination memory owner.
 * @param args Saved read registers.
 * @return Received count, EOF, negative error or kWaitForIo.
 */
int ReadPipe(Process& process, const uint64_t* args) noexcept {
    Pipe& pipe = *static_cast<PipeEnd*>(process.descriptors_[args[0]].Get())->pipe_;
    if (args[2] == 0) {
        return 0;
    }
    if (pipe.count_ == 0) {
        if (pipe.writer_.references_ == 0) {
            return 0;
        }
        return (pipe.reader_.status_ & kOpenNonblock) != 0 ? -kAgain : kWaitForIo;
    }
    const size_t count = args[2] < pipe.count_ ? args[2] : pipe.count_;
    if (!process.space_.PrepareWrite(args[1], count)) {
        return -kFault;
    }
    const size_t first = count < kCapacity - pipe.head_ ? count : kCapacity - pipe.head_;
    static_cast<void>(process.space_.WriteDirect(args[1], pipe.bytes_ + pipe.head_, first));
    static_cast<void>(process.space_.WriteDirect(args[1] + first, pipe.bytes_, count - first));
    const bool wasWritable = kCapacity - pipe.count_ >= kAtomicWrite;
    pipe.head_             = (pipe.head_ + count) % kCapacity;
    pipe.count_ -= count;
    WakeIoWaiters(pipe.writer_.waiters_);
    if (!wasWritable && kCapacity - pipe.count_ >= kAtomicWrite) {
        WakeIoWaiters(MultiplexedIoWaitQueue());
    }
    return static_cast<int>(count);
}

/**
 * @brief Publishes bytes atomically for requests at or below PIPE_BUF.
 * @param process Caller and source memory owner.
 * @param args Saved write registers.
 * @return Written count, negative error or kWaitForIo.
 */
int WritePipe(Process& process, const uint64_t* args) noexcept {
    Pipe& pipe = *static_cast<PipeEnd*>(process.descriptors_[args[0]].Get())->pipe_;
    if (args[2] == 0) {
        return 0;
    }
    if (pipe.reader_.references_ == 0) {
        return -kBrokenPipe;
    }
    const size_t free = kCapacity - pipe.count_;
    if (free == 0 || (args[2] <= kAtomicWrite && args[2] > free)) {
        return (pipe.writer_.status_ & kOpenNonblock) != 0 ? -kAgain : kWaitForIo;
    }
    const size_t count = args[2] < free ? args[2] : free;
    if (!process.space_.Allows(args[1], count, MemoryAccess::READ_ONLY)) {
        return -kFault;
    }
    const size_t tail  = (pipe.head_ + pipe.count_) % kCapacity;
    const size_t first = count < kCapacity - tail ? count : kCapacity - tail;
    static_cast<void>(process.space_.Read(pipe.bytes_ + tail, args[1], first));
    static_cast<void>(process.space_.Read(pipe.bytes_, args[1] + first, count - first));
    const bool wasReadable = pipe.count_ != 0;
    pipe.count_ += count;
    WakeIoWaiters(pipe.reader_.waiters_);
    if (!wasReadable) {
        WakeIoWaiters(MultiplexedIoWaitQueue());
    }
    return static_cast<int>(count);
}

/**
 * @brief Observes a pipe queue and its opposite endpoint lifetime.
 * @param description Valid read or write pipe description.
 * @return Readiness bits, including hangup even when unread bytes remain.
 */
uint16_t PipeEvents(const OpenDescription& description) noexcept {
    const Pipe& pipe = *static_cast<const PipeEnd&>(description).pipe_;
    if (description.kind_ == DescriptorKind::PIPE_READ) {
        return (pipe.count_ != 0 ? kPollReadMask : 0) |
               (pipe.writer_.references_ == 0 ? kPollHangup : 0);
    }
    if (pipe.reader_.references_ == 0) {
        return kPollError;
    }
    return kCapacity - pipe.count_ >= kAtomicWrite ? kPollWriteMask : 0;
}

/**
 * @brief Returns an endpoint's direct I/O wait queue when applicable.
 * @param description Open description that might be a pipe endpoint.
 * @return A borrowed queue or null for other kinds of descriptor.
 */
WaitQueue* PipeWaitQueue(OpenDescription& description) noexcept {
    if (description.kind_ == DescriptorKind::PIPE_READ ||
        description.kind_ == DescriptorKind::PIPE_WRITE) {
        return &static_cast<PipeEnd&>(description).waiters_;
    }
    return nullptr;
}

}  // namespace XOS::MiniOS::Detail
