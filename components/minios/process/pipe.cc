/**
 * @file pipe.cc
 * @brief Byte queues with inherited endpoints, EOF and atomic small writes.
 */

#include "process/pipe.h"

#include "process/epoll.h"
#include "process/profile.h"
#include "process/ready-queue.h"
#include "process/signal.h"
#include "process/pipe-buffer.h"
#include "net/local-socket.h"

#include "kernel/frame-allocator.h"
#include "abi/file.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "process/io-wait.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

constexpr size_t kAtomicWrite = kPageSize;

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
     * @brief Circular storage shared by both ends, with payload pages allocated on demand.
     */
    PipeBuffer buffer_;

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

constinit KernelObjectPool<Pipe> g_pipes;

/**
 * @brief Returns the ring frame and metadata after both endpoints are gone.
 */
void DestroyPipe(Pipe& pipe) noexcept {
    pipe.buffer_.Release();
    g_pipes.Destroy(pipe);
}

/**
 * @brief Completes a waiting scalar read directly when a small write fits in full.
 * @details Leased mappings must already be writable. Other address spaces, observers, vectors,
 * signals and invalid buffers retain the ordinary queue and syscall retry path.
 */
bool HandOff(Process& process, Pipe& pipe, const IoVector& source, size_t count) noexcept {
    Thread* reader = pipe.reader_.waiters_.first_;
    if (!reader || reader->process_ != &process || reader->wait_next_ || count > kAtomicWrite ||
        pipe.reader_.Watched() || pipe.writer_.Watched() || MultiplexedIoWaitQueue().first_ ||
        DisplayIoWaitQueue().first_ || reader->parked_call_ != ThreadState::IO ||
        DeliverableSignals(*reader)) {
        return false;
    }

    auto&              registers   = reader->frame_.registers_;
    constexpr uint64_t kCompatRead = 63;
    if (registers[8] !=
            (process.compat_abi_ ? kCompatRead : static_cast<uint64_t>(Syscall::READ)) ||
        !process.descriptors_.Contains(registers[0]) ||
        process.descriptors_[registers[0]].Get() != &pipe.reader_ || registers[2] < count) {
        return false;
    }

    /*
     * Stage in unused ring space so overlapping caller buffers remain valid.
     */
    if (!process.space_.Read(pipe.buffer_.At(0), source.address_, count) ||
        !(process.workers_ ? process.space_.WriteDirect(registers[1], pipe.buffer_.At(0), count)
                           : process.space_.Write(registers[1], pipe.buffer_.At(0), count))) {
        return false;
    }
    SetThreadState(*reader, ThreadState::RUNNABLE);
    registers[0] = count;
    reader->frame_.pc_ += 4;
    reader->local_handoff_ = Handoff::PIPE;
    reader->parked_call_   = ThreadState::FREE;
    if (reader->io_begin_) {
#if MINIOS_MODULE_profile
        CompleteProfileIo(*reader, false);
#endif
    }
    return true;
}

/**
 * @brief Wakes the opposite endpoint and pollers after the final close.
 * @param description Endpoint that closed.
 */
void ReleasePipeEnd(OpenDescription& description) noexcept {
    Pipe&    pipe = *static_cast<PipeEnd&>(description).pipe_;
    PipeEnd& opposite =
        description.kind_ == DescriptorKind::PIPE_READ ? pipe.writer_ : pipe.reader_;
    NotifyReadiness(opposite, kPollHangup | kPollError);
    WakeIoWaiters(opposite.waiters_);
    if (description.kind_ == DescriptorKind::PIPE_WRITE) {
        WakeIoWaiters(DisplayIoWaitQueue());
    }
    WakeIoWaiters(MultiplexedIoWaitQueue());
    if (!opposite.references_) {
        DestroyPipe(pipe);
    }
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
    if ((flags & ~(kOpenCloseOnExec | kOpenCloseOnFork | kOpenNonblock)) != 0) {
        return -kInvalid;
    }
    int descriptors[2];
    if (!process.space_.PrepareWrite(output, sizeof(descriptors))) {
        return -kFault;
    }

    const unsigned slotFlags = InheritanceFlags(flags);
    Pipe*          pipe      = g_pipes.Create();
    if (!pipe) {
        return -kNoMemory;
    }
    if (!pipe->buffer_.Initialize(PipeBuffer::kDefault)) {
        g_pipes.Destroy(*pipe);
        return -kNoMemory;
    }
    pipe->Initialize(flags);
    descriptors[0] = ClaimDescriptor(process, pipe->reader_, slotFlags);
    if (descriptors[0] < 0) {
        DestroyPipe(*pipe);
        return descriptors[0];
    }
    descriptors[1] = ClaimDescriptor(process, pipe->writer_, slotFlags);
    if (descriptors[1] < 0) {
        /*
         * Closing the only published endpoint releases both allocations.
         */
        process.descriptors_.Reset(descriptors[0]);
        return descriptors[1];
    }
    static_cast<void>(process.space_.WriteDirect(output, descriptors, sizeof(descriptors)));
    return 0;
}

/**
 * @brief Reserves space for the whole request before publishing a single ring update.
 * @param process Calling address space.
 * @param endpoint Read or write description selected by the descriptor dispatcher.
 * @param vectors Stable kernel copy of all ranges.
 * @param entries Range count.
 * @param length Total transfer size used for PIPE_BUF atomicity.
 * @return Progress in bytes, EOF, an error or a scheduler wait marker.
 */
int TransferPipe(
    Process&         process,
    OpenDescription& endpoint,
    const IoVectors& vectors,
    unsigned         entries,
    size_t           length) noexcept {
    if (!length) {
        return 0;
    }
    Pipe&        pipe      = *static_cast<PipeEnd&>(endpoint).pipe_;
    const bool   reading   = endpoint.kind_ == DescriptorKind::PIPE_READ;
    const size_t available = reading ? pipe.count_ : pipe.buffer_.Capacity() - pipe.count_;
    if (reading && !available && !pipe.writer_.references_) {
        return 0;
    }
    if (!reading && !pipe.reader_.references_) {
        return -kBrokenPipe;
    }
    if (!available || (!reading && length <= kAtomicWrite && length > available)) {
        return (endpoint.status_ & kOpenNonblock) ? -kAgain : kWaitForIo;
    }

    /*
     * Resolve all destinations first. A bad later range must not consume pipe bytes
     * or expose a partial atomic write to a concurrent reader.
     */
    const size_t count = length < available ? length : available;
    if (!reading && !pipe.count_ && entries == 1 && HandOff(process, pipe, vectors[0], count)) {
        return static_cast<int>(count);
    }
    size_t cursor =
        reading ? pipe.head_ : (pipe.head_ + pipe.count_) & (pipe.buffer_.Capacity() - 1);
    if (!reading && !pipe.buffer_.Reserve(cursor, count)) {
        return -kNoMemory;
    }
    if (const int error =
            pipe.buffer_.CopyUser(process.space_, cursor, vectors, entries, count, reading)) {
        return error;
    }
    cursor           = (cursor + count) & (pipe.buffer_.Capacity() - 1);
    const bool ready = reading ? (pipe.buffer_.Capacity() - pipe.count_ < kAtomicWrite &&
                                  pipe.buffer_.Capacity() - pipe.count_ + count >= kAtomicWrite)
                               : !pipe.count_;
    if (reading) {
        pipe.head_ = cursor;
        pipe.count_ -= count;
        if (!pipe.count_ && pipe.buffer_.Capacity() > kPageSize) {
            pipe.head_ = 0;
            pipe.buffer_.Trim();
        }
        WakeIoWaiters(pipe.writer_.waiters_);
    } else {
        pipe.count_ += count;
        WakeIoWaiters(pipe.reader_.waiters_);
    }
    const bool watched = pipe.reader_.Watched() || pipe.writer_.Watched();
    if (watched) {
        NotifyReadiness(pipe.reader_, reading ? 0 : kPollReadMask);
        NotifyReadiness(pipe.writer_, reading ? kPollWriteMask : 0);
    }

    /*
     * A blocked splice can consume less than the ordinary POLLOUT threshold.
     */
    if (ready || watched || (reading && MultiplexedIoWaitQueue().first_)) {
        if (!reading) {
            WakeIoWaiters(DisplayIoWaitQueue());
        }
        WakeIoWaiters(MultiplexedIoWaitQueue());
    }
    return static_cast<int>(count);
}

/**
 * @brief Exchanges complete rings without copying, or copies partial and wrapped prefixes.
 * @param process Owner of both pipe descriptors.
 * @param args Native or compatibility AArch64 splice or tee registers.
 * @param duplicate True for tee, which leaves input ownership and position unchanged.
 * @return Progress, EOF, error or a scheduler wait marker.
 */
int SplicePipes(Process& process, const uint64_t* args, bool duplicate) noexcept {
    const size_t   length = args[duplicate ? 2 : 4];
    const unsigned flags  = args[duplicate ? 3 : 5];
    if (!length) {
        return 0;
    }
    if (flags & ~15u) {
        return -kInvalid;
    }

    auto* source      = ResolveDescriptor(process, args[0]);
    auto* destination = ResolveDescriptor(process, args[duplicate ? 1 : 2]);
    if (!source || !destination) {
        return -kBadDescriptor;
    }

    const auto from = source->Get()->kind_;
    const auto to   = destination->Get()->kind_;
    if (!duplicate && (args[1] || args[3])) {
        return -kIllegalSeek;
    }
#if MINIOS_MODULE_local_sockets
    if (!duplicate &&
        ((from == DescriptorKind::PIPE_READ && to == DescriptorKind::LOCAL_SOCKET) ||
         (from == DescriptorKind::LOCAL_SOCKET && to == DescriptorKind::PIPE_WRITE))) {
        const bool send = from == DescriptorKind::PIPE_READ;
        auto&      end  = *static_cast<PipeEnd*>((send ? source : destination)->Get());
        auto&      pipe = *end.pipe_;
        if (!send && !pipe.reader_.references_) {
            return -kBrokenPipe;
        }
        if (send && !pipe.count_ && !pipe.writer_.references_) {
            return 0;
        }

        const size_t capacity  = pipe.buffer_.Capacity();
        const size_t available = send ? pipe.count_ : capacity - pipe.count_;
        const size_t offset    = send ? pipe.head_ : (pipe.head_ + pipe.count_) & (capacity - 1);
        const int    moved     = SpliceLocal(
            process,
            *(send ? destination : source)->Get(),
            pipe.buffer_,
            offset,
            length < available ? length : available,
            send,
            (flags & 2) || (end.status_ & kOpenNonblock));
        if (moved <= 0) {
            return moved;
        }
        if (send) {
            pipe.head_ = (pipe.head_ + moved) & (capacity - 1);
            pipe.count_ -= moved;
            if (!pipe.count_) {
                pipe.head_ = 0;
                pipe.buffer_.Trim();
            }
            WakeIoWaiters(pipe.writer_.waiters_);
        } else {
            pipe.count_ += moved;
            WakeIoWaiters(pipe.reader_.waiters_);
            WakeIoWaiters(DisplayIoWaitQueue());
        }
        NotifyReadiness(pipe.reader_, send ? 0 : kPollReadMask);
        NotifyReadiness(pipe.writer_, send ? kPollWriteMask : 0);
        WakeIoWaiters(MultiplexedIoWaitQueue());
        return moved;
    }
#endif
    if (from != DescriptorKind::PIPE_READ || to != DescriptorKind::PIPE_WRITE) {
        return -kInvalid;
    }

    auto& input  = *static_cast<PipeEnd*>(source->Get())->pipe_;
    auto& output = *static_cast<PipeEnd*>(destination->Get())->pipe_;
    if (&input == &output) {
        return -kInvalid;
    }
    if (!output.reader_.references_) {
        return -kBrokenPipe;
    }
    if (!input.count_ && !input.writer_.references_) {
        return 0;
    }

    const size_t room = output.buffer_.Capacity() - output.count_;
    if (!input.count_ || !room) {
        const bool nonblock =
            (flags & 2) || ((input.reader_.status_ | output.writer_.status_) & kOpenNonblock);
        return nonblock ? -kAgain : kWaitForIo;
    }
    size_t count = length < input.count_ ? length : input.count_;
    if (count > room) {
        count = room;
    }
    if (!duplicate && !output.count_ && count == input.count_ &&
        output.buffer_.Capacity() == input.buffer_.Capacity()) {
        output.buffer_.Swap(input.buffer_);
        output.head_ = input.head_;
    } else if (!output.buffer_.Transfer(
                   input.buffer_,
                   input.head_,
                   (output.head_ + output.count_) & (output.buffer_.Capacity() - 1),
                   count,
                   !duplicate)) {
        return -kNoMemory;
    }
    output.count_ += count;
    if (!duplicate) {
        input.head_ = (input.head_ + count) & (input.buffer_.Capacity() - 1);
        input.count_ -= count;
        if (!input.count_) {
            input.head_ = 0;
            input.buffer_.Trim();
        }
        WakeIoWaiters(input.writer_.waiters_);
        NotifyReadiness(input.reader_, 0);
        NotifyReadiness(input.writer_, kPollWriteMask);
    }
    WakeIoWaiters(output.reader_.waiters_);
    NotifyReadiness(output.reader_, kPollReadMask);
    NotifyReadiness(output.writer_, 0);
    WakeIoWaiters(DisplayIoWaitQueue());
    WakeIoWaiters(MultiplexedIoWaitQueue());
    return static_cast<int>(count);
}

/**
 * @brief Rounds capacity to a power-of-two page count and preserves unread bytes on resize.
 */
int ControlPipeSize(OpenDescription& file, bool resize, uint64_t bytes) noexcept {
    if (file.kind_ != DescriptorKind::PIPE_READ && file.kind_ != DescriptorKind::PIPE_WRITE) {
        return -kBadDescriptor;
    }

    auto& pipe = *static_cast<PipeEnd&>(file).pipe_;
    if (!resize) {
        return pipe.buffer_.Capacity();
    }
    if (bytes > INT32_MAX) {
        return -kInvalid;
    }
    if (bytes > PipeBuffer::kMaximum) {
        return -kPermission;
    }
    size_t capacity = kPageSize;
    while (capacity < bytes) {
        capacity *= 2;
    }
    if (capacity < pipe.count_) {
        return -kBusy;
    }
    if (capacity == pipe.buffer_.Capacity()) {
        return capacity;
    }
    PipeBuffer fresh{};
    if (!fresh.Initialize(capacity)) {
        return -kNoMemory;
    }
    if (!fresh.Transfer(pipe.buffer_, pipe.head_, 0, pipe.count_, true)) {
        fresh.Release();
        return -kNoMemory;
    }
    pipe.buffer_.Swap(fresh);
    fresh.Release();
    pipe.head_ = 0;
    WakeIoWaiters(pipe.writer_.waiters_);
    WakeIoWaiters(MultiplexedIoWaitQueue());
    NotifyReadiness(pipe.writer_, kPollWriteMask);
    return capacity;
}

size_t PipeAvailable(const OpenDescription& file) noexcept {
    const auto count = static_cast<const PipeEnd&>(file).pipe_->count_;
    return file.kind_ == DescriptorKind::PIPE_READ
               ? count
               : static_cast<const PipeEnd&>(file).pipe_->buffer_.Capacity() - count;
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

    return pipe.buffer_.Capacity() - pipe.count_ >= kAtomicWrite ? kPollWriteMask : 0;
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
