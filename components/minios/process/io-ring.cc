/**
 * @file io-ring.cc
 * @brief Shared AArch64 I/O rings with fixed buffers, ordered chains and deferred poll.
 */

#include "process/io-ring.h"

#include "process/ring-source.h"
#include "arch/platform.h"
#include "abi/file.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "arch/arm64/physical-pages.h"
#include "drivers/dma.h"
#include "drivers/virtio-block.h"
#include "fs/file-system.h"
#include "kernel/frame-allocator.h"
#include "process/epoll.h"
#include "process/event-fd.h"
#include "process/event-wait.h"
#include "process/io-wait.h"
#include "net/local-socket.h"
#include "process/pipe.h"
#include "process/task.h"
#include "process/subscription-list.h"
#include "process/ring-area.h"
#include "process/ring-link.h"
#include "process/ring-buffers.h"
#include "process/ready-queue.h"
#include "user/include/sys/io_uring.h"

namespace XOS::MiniOS::Detail {

using namespace Abi;

constexpr unsigned kMaximum  = RingArea::kMaximumPages * kUserPage / sizeof(io_uring_sqe);
constexpr unsigned kData     = 64;
constexpr int      kCanceled = 125;
static_assert(kData + 2 * kMaximum * sizeof(io_uring_cqe) <= RingArea::kMaximumPages * kUserPage);

/**
 * @brief Only the user-owned indices are loaded from the mapped control pages.
 */
class Ring : public OpenDescription {
public:

    /**
     * @brief Mapped submission, completion and operation storage.
     */
    RingArea pages_[3];

    /**
     * @brief Private reference survives close or reuse of the registered number.
     */
    Descriptor notification_;

    /**
     * @brief Attaches or detaches the completion counter.
     * @param process Owner of the supplied descriptor table.
     * @param args Register arguments.
     * @return Zero on success or a negative error.
     */
    int RegisterCounter(Process& process, const uint64_t* args) noexcept {
        if (args[1] == IORING_UNREGISTER_EVENTFD) {
            if (args[2] || args[3]) {
                return -kInvalid;
            }
            if (!notification_.Get()) {
                return -kNoEntry;
            }
            (void)notification_.Reset();
            return 0;
        }
        if (args[3] != 1) {
            return -kInvalid;
        }
        if (notification_.Get()) {
            return -kBusy;
        }
        int fd;
        if (!process.space_.Read(&fd, args[2], sizeof(fd))) {
            return -kFault;
        }

        auto* slot = ResolveDescriptor(process, fd);
        if (!slot) {
            return -kBadDescriptor;
        }
        if (slot->Get()->kind_ != DescriptorKind::EVENT) {
            return -kInvalid;
        }
        notification_.Attach(*slot->Get(), 0);
        return 0;
    }

    /**
     * @brief Drops the retained notification reference on final close.
     */
    void DropCounter() noexcept {
        (void)notification_.Reset();
    }

    /**
     * @brief Optional process-bound fixed buffers.
     */
    RingBuffers buffers_;

    /**
     * @brief Number of completion slots before wrapping.
     */
    unsigned completions_;

    /**
     * @brief Number of submission slots before wrapping.
     */
    unsigned size_;

    /**
     * @brief Next submission position consumed by the kernel.
     */
    uint32_t head_;

    /**
     * @brief Next completion position published to userspace.
     */
    uint32_t tail_;

    /**
     * @brief Last validated completion head reported by userspace.
     */
    uint32_t consumed_;

    /**
     * @brief Outstanding operations with reserved completion space.
     */
    unsigned pending_;

    /**
     * @brief Threads waiting for a minimum number of published completions.
     */
    WaitQueue waiters_;

    /**
     * @brief Submission order for cancellation by user data, confined to this ring.
     */
    RingRequest* first_;

    /**
     * @brief Insertion slot for the next deferred operation.
     */
    RingRequest** tail_link_;

    /**
     * @brief Accepts only consumer progress within the range actually published.
     */
    unsigned Available() noexcept {
        auto*          words = reinterpret_cast<uint32_t*>(pages_[1].At());
        const uint32_t head  = __atomic_load_n(words, __ATOMIC_ACQUIRE);
        if (head - consumed_ <= tail_ - consumed_) {
            consumed_ = head;
        }
        return tail_ - consumed_;
    }
};

/**
 * @brief One reserved CQ slot. Only the validated fields used on retry survive.
 * @details Each request is indexed by submitting ring, source and address space.
 */
struct RingRequest {
    /**
     * @brief Ring retaining the completion reservation.
     */
    Ring* ring_;

    /**
     * @brief Open description referenced until completion or cancellation.
     */
    OpenDescription* target_;

    /**
     * @brief Process whose address space supplies the buffers.
     */
    Process* owner_;

    /**
     * @brief Submission token copied into the completion.
     */
    uint64_t cookie_;

    /**
     * @brief User virtual address supplied by the operation.
     */
    uintptr_t address_;

    /**
     * @brief Requested transfer extent in bytes.
     */
    uint32_t length_;

    /**
     * @brief Readiness bits required to resume polling.
     */
    uint16_t mask_;

    /**
     * @brief Operation selected by the original submission.
     */
    uint8_t opcode_;

    /**
     * @brief Saved link policy and fixed buffer index for asynchronous retries.
     */
    uint8_t flags_;

    /**
     * @brief Registered buffer index for a fixed transfer.
     */
    uint16_t index_;

    /**
     * @brief Dependent operation held until completion.
     */
    RingLink* next_;

    /**
     * @brief Device-owned page, detached on cancellation until DMA retires.
     */
    BlockRead* block_;

    /**
     * @brief Submission order, with an incoming link for cancellation.
     */
    RingRequest* ring_next_;

    /**
     * @brief Backlink into the ring pending list.
     */
    RingRequest** ring_link_;

    /**
     * @brief FIFO of all operations waiting on this open description.
     */
    RingRequest* source_next_;

    /**
     * @brief Backlink into the target readiness list.
     */
    RingRequest** source_link_;

    /**
     * @brief Pending operations bound to the same process address space.
     */
    RingRequest* owner_next_;

    /**
     * @brief Backlink into the process cancellation list.
     */
    RingRequest** owner_link_;
};

static_assert(sizeof(RingRequest) <= 120);

namespace {

constinit KernelObjectPool<Ring>     g_rings;
constinit KernelObjectPool<RingLink> g_links;
constexpr unsigned                   kLinks = IOSQE_IO_LINK | IOSQE_IO_HARDLINK;

/**
 * @brief Identifies operations that bind to a registered vector.
 * @param opcode Submission opcode.
 * @return True for either fixed transfer direction.
 */
bool Fixed(unsigned opcode) noexcept {
    return opcode == IORING_OP_READ_FIXED || opcode == IORING_OP_WRITE_FIXED;
}

/**
 * @brief Checks whether a transfer reads into the caller's buffer.
 * @param opcode Submission opcode.
 * @return True for an ordinary or fixed read.
 */
bool Reading(unsigned opcode) noexcept {
    return opcode == IORING_OP_READ || opcode == IORING_OP_READ_FIXED ||
           opcode == MINIOS_OP_READ_SNAPSHOT;
}

/**
 * @brief Identifies operations needing a stable target while waiting in a chain.
 * @param opcode Submission opcode.
 * @return True for descriptor-based operations.
 */
bool UsesTarget(unsigned opcode) noexcept {
    return Fixed(opcode) || Reading(opcode) || opcode == IORING_OP_WRITE ||
           opcode == IORING_OP_FSYNC || opcode == IORING_OP_POLL_ADD;
}

/**
 * @brief Detaches a pending successor from a closing source.
 * @param item Waiting operation.
 */
void Detach(RingLink& item) noexcept {
    if (item.target_) {
        UnlinkSubscription<&RingLink::source_next_, &RingLink::source_link_>(item);
        item.target_ = nullptr;
    }
}

constinit KernelObjectPool<RingRequest> g_requests;
constinit KernelObjectPool<RingSource>  g_sources;
constinit RingSource*                   g_sampled   = nullptr;
constinit RingSource*                   g_ready     = nullptr;
constinit RingSource**                  g_readyTail = &g_ready;

/**
 * @brief Schedules a source once, without allocating memory in a producer.
 */
void Queue(RingSource& source) noexcept {
    if (!source.ready_link_) {
        source.ready_link_ = g_readyTail;
        *g_readyTail       = &source;
        g_readyTail        = &source.ready_next_;
    }
}

/**
 * @brief Detaches even a queued source on cancellation or final close.
 */
void Dequeue(RingSource& source) noexcept {
    if (!source.ready_next_) {
        g_readyTail = source.ready_link_;
    }
    UnlinkSubscription<&RingSource::ready_next_, &RingSource::ready_link_>(source);
    source.ready_link_ = nullptr;
    source.ready_next_ = nullptr;
}

/**
 * @brief Leaves device input and user-updated CQ heads on the sampling path.
 */
bool NeedsSampling(DescriptorKind kind) noexcept {
    switch (kind) {
    case DescriptorKind::EVENT:
    case DescriptorKind::TIMER:
    case DescriptorKind::LOCAL_SOCKET:
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE:   return false;
    default:                           return true;
    }
}

/**
 * @brief Publishes a single complete record before updating the shared tail.
 */
void Complete(Ring& ring, uint64_t cookie, int result) noexcept {
    const unsigned slot = ring.tail_ & (ring.completions_ - 1);
    auto*          event =
        reinterpret_cast<io_uring_cqe*>(ring.pages_[1].At(kData + slot * sizeof(io_uring_cqe)));
    *event      = {cookie, result, 0};
    auto* words = reinterpret_cast<uint32_t*>(ring.pages_[1].At());
    __atomic_store_n(words + 1, ++ring.tail_, __ATOMIC_RELEASE);
    if (auto* counter = ring.notification_.Get()) {
        SignalEventFd(*counter);
    }
    if (ring.waiters_.first_) {
        const unsigned available = ring.Available();
        for (Thread* waiter = ring.waiters_.first_; waiter;) {
            Thread* next = waiter->wait_next_;

            /*
             * The original min_complete argument is stable until the SVC restarts.
             */
            if (waiter->frame_.registers_[2] <= available) {
                SetThreadState(*waiter, ThreadState::RUNNABLE);
            }
            waiter = next;
        }
    }
    NotifyReadiness(ring, kPollReadMask);
    WakeIoWaiters(MultiplexedIoWaitQueue());
}

/**
 * @brief Drops a reserved suffix without recursive destruction.
 * @param ring Ring with one pending count per link.
 * @param item First successor.
 * @param publish True for cancellation, false for rollback or final close.
 */
void Discard(Ring& ring, RingLink* item, bool publish) noexcept {
    while (item) {
        auto* current = item;
        item          = current->next_;
        Detach(*current);
        --ring.pending_;
        if (publish) {
            Complete(ring, current->operation_.user_data, -kCanceled);
        }
        g_links.Destroy(*current);
    }
}

/**
 * @brief Removes a weak request, optionally returning its reserved completion.
 */
void Remove(RingRequest& request, int result, bool publish) noexcept {
    if (request.block_) {
        request.block_->cookie_ = nullptr;
    }
    Ring&       ring   = *request.ring_;
    RingSource& source = *request.target_->ring_source_;
    if (!request.ring_next_) {
        ring.tail_link_ = request.ring_link_;
    }
    if (!request.source_next_) {
        source.tail_ = request.source_link_;
    }
    UnlinkSubscription<&RingRequest::ring_next_, &RingRequest::ring_link_>(request);
    UnlinkSubscription<&RingRequest::source_next_, &RingRequest::source_link_>(request);
    UnlinkSubscription<&RingRequest::owner_next_, &RingRequest::owner_link_>(request);
    if (!source.first_) {
        if (source.ready_link_) {
            Dequeue(source);
        }
        if (source.sampled_link_) {
            UnlinkSubscription<&RingSource::sampled_next_, &RingSource::sampled_link_>(source);
        }
        request.target_->ring_source_ = nullptr;
        g_sources.Destroy(source);
    }
    --ring.pending_;
    if (publish) {
        Complete(ring, request.cookie_, result);
    }
    Discard(ring, request.next_, publish);
    g_requests.Destroy(request);
}

/**
 * @brief Mappings retain their own frame references after the descriptor disappears.
 */
void Release(OpenDescription& description) noexcept {
    auto& ring = static_cast<Ring&>(description);
    WakeIoWaiters(ring.waiters_);
    while (ring.first_) {
        Remove(*ring.first_, 0, false);
    }
    ring.DropCounter();
    ring.buffers_.Release();
    for (auto& region : ring.pages_) {
        region.Release();
    }
    g_rings.Destroy(ring);
}

/**
 * @brief Performs immediately available byte I/O without blocking the submitting thread.
 */
int Transfer(Process& process, OpenDescription& file, const io_uring_sqe& op) noexcept {
    const bool read = Reading(op.opcode);
    if (op.rw_flags) {
        return -kUnsupported;
    }

    const uint64_t args[] = {static_cast<uint64_t>(op.fd), op.addr, op.len, op.off, 0, 0};
    if (file.kind_ == DescriptorKind::FILE) {
        const auto call = op.off == UINT64_MAX ? (read ? Syscall::READ : Syscall::WRITE)
                                               : (read ? Syscall::PREAD : Syscall::PWRITE);
        return DispatchFile(process, call, args);
    }
    if (op.off && op.off != UINT64_MAX) {
        return -kIllegalSeek;
    }
#if MINIOS_MODULE_local_sockets
    if (file.kind_ == DescriptorKind::LOCAL_SOCKET) {
        const IoVectors vector{op.addr, op.len};
        return TransferLocal(process, file, vector, 1, op.len, read);
    }
#endif
    if (file.kind_ == DescriptorKind::PIPE_READ || file.kind_ == DescriptorKind::PIPE_WRITE) {
        if (read != (file.kind_ == DescriptorKind::PIPE_READ)) {
            return -kBadDescriptor;
        }

        const IoVectors vector{op.addr, op.len};
        return TransferPipe(process, file, vector, 1, op.len);
    }
    if (file.kind_ == DescriptorKind::EVENT || file.kind_ == DescriptorKind::TIMER) {
        return TransferEventFd(process, file, op.addr, op.len, read);
    }

    return -kUnsupported;
}

/**
 * @brief Captures the SQE so the submission slot can be reused immediately.
 * @param owner Process retaining user addresses.
 * @param ring Submission ring.
 * @param file Weak target of the deferred request.
 * @param op Head operation.
 * @param next Successors reserved at submission.
 * @param block Optional prevalidated device read page.
 * @return The internal deferred marker or an allocation error.
 */
int Defer(
    Process&            owner,
    Ring&               ring,
    OpenDescription&    file,
    const io_uring_sqe& op,
    RingLink*           next,
    BlockRead*          block = nullptr) noexcept {
    auto* request = g_requests.Create();
    if (!request) {
        return -kNoMemory;
    }
    if (!file.ring_source_) {
        auto* source = g_sources.Create();
        if (!source) {
            g_requests.Destroy(*request);
            return -kNoMemory;
        }

        source->tail_ = &source->first_;
        if (NeedsSampling(file.kind_) && !block) {
            InsertSubscription<&RingSource::sampled_next_, &RingSource::sampled_link_>(
                g_sampled, *source);
        }
        file.ring_source_ = source;
    }
    auto& source          = *file.ring_source_;
    request->ring_        = &ring;
    request->target_      = &file;
    request->owner_       = &owner;
    request->cookie_      = op.user_data;
    request->address_     = op.addr;
    request->length_      = op.len;
    request->opcode_      = op.opcode;
    request->index_       = op.buf_index;
    request->flags_       = op.flags;
    request->next_        = next;
    request->mask_        = op.opcode == IORING_OP_POLL_ADD
                                ? op.poll_events
                                : (Reading(op.opcode) ? kPollReadMask : kPollWriteMask);
    request->ring_link_   = ring.tail_link_;
    *ring.tail_link_      = request;
    ring.tail_link_       = &request->ring_next_;
    request->source_link_ = source.tail_;
    *source.tail_         = request;
    source.tail_          = &request->source_next_;
    InsertSubscription<&RingRequest::owner_next_, &RingRequest::owner_link_>(
        owner.ring_requests_, *request);
    ++ring.pending_;
    if (block) {
        block->cookie_ = request;
        if (!QueueBlockRead(*block)) {
            request->next_ = nullptr;
            Remove(*request, 0, false);
            return -kIo;
        }

        request->block_ = block;
    }
    return kWaitForIo;
}

/**
 * @brief Runs an operation or reserves a deferred completion with its successors.
 * @param process Submitting process.
 * @param ring Ring receiving completions.
 * @param op Validated submission snapshot.
 * @param next Reserved suffix, transferred only on deferral.
 * @return Immediate result or wait marker.
 */
int Submit(Process& process, Ring& ring, const io_uring_sqe& op, RingLink* next) noexcept {
    if ((op.flags & ~kLinks) || (op.flags & kLinks) == kLinks || op.personality || op.ioprio) {
        return -kUnsupported;
    }
    if (op.opcode == IORING_OP_NOP) {
        return 0;
    }
    if (op.opcode == IORING_OP_POLL_REMOVE || op.opcode == IORING_OP_ASYNC_CANCEL) {
        if (op.rw_flags) {
            return -kUnsupported;
        }
        for (auto* request = ring.first_; request; request = request->ring_next_) {
            if (request->cookie_ == op.addr &&
                (op.opcode == IORING_OP_ASYNC_CANCEL || request->opcode_ == IORING_OP_POLL_ADD)) {
                Remove(*request, -kCanceled, true);
                return 0;
            }
        }
        return -kNoEntry;
    }
    if (!UsesTarget(op.opcode)) {
        return -kUnsupported;
    }
    Descriptor* slot = ResolveDescriptor(process, op.fd);
    if (!slot) {
        return -kBadDescriptor;
    }

    auto& file = *slot->Get();
    if (Fixed(op.opcode) && !ring.buffers_.Contains(process, op.buf_index, op.addr, op.len)) {
        return -kFault;
    }
    if (op.opcode == IORING_OP_POLL_ADD) {
        if (op.len || op.poll32_events > UINT16_MAX || &file == &ring) {
            return -kUnsupported;
        }
        bool arm = false;
        if (const auto events = DescriptionEvents(file, op.poll_events, arm)) {
            return events;
        }

        return Defer(process, ring, file, op, next);
    }
    if (op.opcode == MINIOS_OP_READ_SNAPSHOT) {
        if (file.kind_ != DescriptorKind::FILE || op.rw_flags || !op.len || op.len > 3072) {
            return -kInvalid;
        }

        const auto page = ClaimDmaFrame();
        if (!page) {
            return -kNoMemory;
        }

        auto* block  = new (reinterpret_cast<void*>(page)) BlockRead;
        int   result = PlanFileRead(file, op.off, op.len, *block);
        if (!result) {
            result = Defer(process, ring, file, op, next, block);
        }
        if (result != kWaitForIo) {
            ReleaseDmaFrame(page);
        }
        return result;
    }
    if (op.opcode == IORING_OP_FSYNC) {
        const uint64_t args[] = {static_cast<uint64_t>(op.fd), 0, 0, 0, 0, 0};
        return op.rw_flags ? -kUnsupported : DispatchFile(process, Syscall::FSYNC, args);
    }

    const int result = Transfer(process, file, op);
    return result == kWaitForIo ? Defer(process, ring, file, op, next) : result;
}

/**
 * @brief Checks whether the next link must be cancelled.
 * @param opcode Completed operation.
 * @param flags Link policy.
 * @param length Expected transfer length.
 * @param result Completion status.
 * @return True after a soft-linked failure or short byte transfer.
 */
bool Broken(unsigned opcode, unsigned flags, uint32_t length, int result) noexcept {
    const bool bytes = Fixed(opcode) || Reading(opcode) || opcode == IORING_OP_WRITE;
    return !(flags & IOSQE_IO_HARDLINK) &&
           (result < 0 || (bytes && static_cast<unsigned>(result) != length));
}

/**
 * @brief Runs ready successors iteratively, transferring ownership to a deferred head.
 * @param process Original submitter.
 * @param ring Submission ring.
 * @param item First waiting successor.
 */
void Advance(Process& process, Ring& ring, RingLink* item) noexcept {
    while (item) {
        const auto op    = item->operation_;
        auto*      next  = item->next_;
        auto*      slot  = ResolveDescriptor(process, op.fd);
        const bool stale = UsesTarget(op.opcode) && (!slot || slot->Get() != item->target_);
        Detach(*item);
        g_links.Destroy(*item);
        --ring.pending_;
        const int result = stale ? -kBadDescriptor : Submit(process, ring, op, next);
        if (result == kWaitForIo) {
            return;
        }
        Complete(ring, op.user_data, result);
        if (Broken(op.opcode, op.flags, op.len, result)) {
            Discard(ring, next, true);
            return;
        }
        item = next;
    }
}

/**
 * @brief Copies a submitted entry before any completion can overwrite its storage.
 * @param ring Submission ring.
 * @param offset Sequence relative to the consumed head.
 * @param op Output snapshot.
 * @return False for a corrupt array index.
 */
bool Snapshot(Ring& ring, unsigned offset, io_uring_sqe& op) noexcept {
    const auto indexOffset = kData + ((ring.head_ + offset) & (ring.size_ - 1)) * sizeof(uint32_t);
    const unsigned index   = __atomic_load_n(
        reinterpret_cast<uint32_t*>(ring.pages_[0].At(indexOffset)), __ATOMIC_RELAXED);
    if (index >= ring.size_) {
        return false;
    }
    op = *reinterpret_cast<const io_uring_sqe*>(ring.pages_[2].At(index * sizeof(io_uring_sqe)));
    return true;
}

/**
 * @brief Reserves all CQ slots and snapshots linked SQEs before the first side effect.
 * @param process Submitting process.
 * @param ring Submission ring.
 * @param count Slots remaining in this enter call.
 * @param room Available completion slots.
 * @return Number of consumed entries or an error without consuming the chain.
 */
int SubmitGroup(Process& process, Ring& ring, unsigned count, unsigned room) noexcept {
    io_uring_sqe first;
    if (!Snapshot(ring, 0, first)) {
        auto* words = reinterpret_cast<uint32_t*>(ring.pages_[0].At());
        __atomic_add_fetch(words + 5, 1u, __ATOMIC_RELAXED);
        return 1;
    }
    unsigned   used  = 1;
    RingLink*  chain = nullptr;
    RingLink** tail  = &chain;
    unsigned   flags = first.flags;
    while ((flags & kLinks) && used < count) {
        if (used == room) {
            Discard(ring, chain, false);
            return -kBusy;
        }

        auto* item = g_links.Create();
        if (!item) {
            Discard(ring, chain, false);
            return -kNoMemory;
        }
        if (!Snapshot(ring, used, item->operation_)) {
            g_links.Destroy(*item);
            Discard(ring, chain, false);
            return -kInvalid;
        }

        auto& op = item->operation_;
        if (UsesTarget(op.opcode)) {
            if (auto* slot = ResolveDescriptor(process, op.fd)) {
                item->target_ = slot->Get();
                InsertSubscription<&RingLink::source_next_, &RingLink::source_link_>(
                    item->target_->ring_links_, *item);
            }
        }
        *tail = item;
        tail  = &item->next_;
        flags = op.flags;
        ++used;
        ++ring.pending_;
    }
    const int result = Submit(process, ring, first, chain);
    if (result != kWaitForIo) {
        Complete(ring, first.user_data, result);
        if (chain) {
            if (Broken(first.opcode, first.flags, first.len, result)) {
                Discard(ring, chain, true);
            } else {
                Advance(process, ring, chain);
            }
        }
    }
    return static_cast<int>(used);
}
}  // namespace

/**
 * @brief Registers a completion counter or changes an idle vector table.
 * @param process Caller.
 * @param args Descriptor, opcode, iovec pointer and count.
 * @return Zero or negative error.
 */
int RegisterRing(Process& process, const uint64_t* args) noexcept {
    if (GetDescriptor(process, args[0]) != DescriptorKind::RING) {
        return -kBadDescriptor;
    }

    auto& ring = static_cast<Ring&>(*process.descriptors_[args[0]].Get());
    if (args[1] == IORING_REGISTER_EVENTFD || args[1] == IORING_UNREGISTER_EVENTFD) {
        return ring.RegisterCounter(process, args);
    }
    if (args[1] != IORING_REGISTER_BUFFERS && args[1] != IORING_UNREGISTER_BUFFERS) {
        return -kUnsupported;
    }
    if (ring.buffers_.Owner() && ring.buffers_.Owner() != &process) {
        return -kPermission;
    }
    for (auto* head = ring.first_; head; head = head->ring_next_) {
        if (Fixed(head->opcode_)) {
            return -kBusy;
        }
        for (auto* item = head->next_; item; item = item->next_) {
            if (Fixed(item->operation_.opcode)) {
                return -kBusy;
            }
        }
    }
    if (args[1] == IORING_REGISTER_BUFFERS) {
        return ring.buffers_.Register(process, args[2], args[3]);
    }
    if (args[2] || args[3] || !ring.buffers_.Owner()) {
        return -kInvalid;
    }
    ring.buffers_.Release();
    return 0;
}

int CreateRing(Process& process, uint64_t count, uintptr_t output) noexcept {
    io_uring_params params{};
    if (!count) {
        return -kInvalid;
    }
    if (!process.space_.Read(&params, output, sizeof(params)) ||
        !process.space_.PrepareWrite(output, sizeof(params))) {
        return -kFault;
    }
    if ((params.flags & ~(IORING_SETUP_CQSIZE | IORING_SETUP_CLAMP)) || params.resv[0] ||
        params.resv[1] || params.resv[2]) {
        return -kInvalid;
    }

    const bool clamp = params.flags & IORING_SETUP_CLAMP;
    if (count > kMaximum && !clamp) {
        return -kInvalid;
    }
    unsigned entries = 1;
    while (entries < count && entries < kMaximum) {
        entries *= 2;
    }
    unsigned completions = 2 * entries;
    if (params.flags & IORING_SETUP_CQSIZE) {
        if (params.cq_entries < entries || (params.cq_entries > 2 * kMaximum && !clamp)) {
            return -kInvalid;
        }
        completions = entries;
        while (completions < params.cq_entries && completions < 2 * kMaximum) {
            completions *= 2;
        }
    }
    Ring* ring = g_rings.Create();
    if (!ring) {
        return -kNoMemory;
    }

    ring->tail_link_   = &ring->first_;
    ring->kind_        = DescriptorKind::RING;
    ring->status_      = kReadWrite;
    ring->release_     = Release;
    ring->size_        = entries;
    ring->completions_ = completions;
    if (!ring->pages_[0].Allocate(kData + entries * sizeof(uint32_t)) ||
        !ring->pages_[1].Allocate(kData + completions * sizeof(io_uring_cqe)) ||
        !ring->pages_[2].Allocate(entries * sizeof(io_uring_sqe))) {
        Release(*ring);
        return -kNoMemory;
    }
    for (unsigned i = 0; i < 2; ++i) {
        auto* words = reinterpret_cast<uint32_t*>(ring->pages_[i].At());
        words[3]    = i ? completions : entries;
        words[2]    = words[3] - 1;
    }
    const auto flags  = params.flags;
    params            = {};
    params.flags      = flags;
    params.sq_entries = entries;
    params.cq_entries = completions;
    params.sq_off     = {0, 4, 8, 12, 16, 20, kData, 0, 0};
    params.cq_off     = {0, 4, 8, 12, 16, kData, 20, 0, 0};
    const int fd      = ClaimDescriptor(process, *ring, kCloseOnExec);
    if (fd < 0) {
        Release(*ring);
        return fd;
    }
    if (!process.space_.WriteDirect(output, &params, sizeof(params))) {
        process.descriptors_.Reset(fd);
        return -kFault;
    }

    return fd;
}

int64_t MapRing(Process& process, const uint64_t* args) noexcept {
    auto&              ring     = static_cast<Ring&>(*process.descriptors_[args[4]].Get());
    constexpr uint64_t populate = 0x8000;
    if (!args[1] || args[2] != (kProtRead | kProtWrite) || (args[3] & ~populate) != kMapShared) {
        return -kInvalid;
    }
    unsigned page;
    switch (args[5]) {
    case IORING_OFF_SQ_RING: page = 0; break;
    case IORING_OFF_CQ_RING: page = 1; break;
    case IORING_OFF_SQES:    page = 2; break;
    default:                 return -kInvalid;
    }
    const auto& region = ring.pages_[page];
    if (args[1] > region.Size()) {
        return -kInvalid;
    }

    const auto      count   = (args[1] + kUserPage - 1) / kUserPage;
    const uintptr_t address = process.space_.FindFree(count);
    if (!address) {
        return -kNoMemory;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!process.space_.MapSharedFrame(address + i * kUserPage, region.At(i * kUserPage))) {
            process.space_.Unmap(address, i);
            return -kNoMemory;
        }
    }
    return address;
}

int EnterRing(Thread& thread, const uint64_t* args, bool retry) noexcept {
    auto& process = *thread.process_;
    if (GetDescriptor(process, args[0]) != DescriptorKind::RING) {
        return -kBadDescriptor;
    }

    auto& ring = static_cast<Ring&>(*process.descriptors_[args[0]].Get());
    if (args[3] & ~uint64_t{IORING_ENTER_GETEVENTS} || args[4] || args[2] > ring.completions_) {
        return -kInvalid;
    }

    auto* words = reinterpret_cast<uint32_t*>(ring.pages_[0].At());
    if (!retry) {
        thread.ring_submitted_ = 0;
        const uint32_t tail    = __atomic_load_n(words + 1, __ATOMIC_ACQUIRE);
        const uint32_t ready   = tail - ring.head_;
        if (ready > ring.size_) {
            return -kInvalid;
        }

        const unsigned count = args[1] < ready ? args[1] : ready;
        while (thread.ring_submitted_ < count) {
            /*
             * Account for requests still awaiting a producer before consuming an SQ slot.
             */
            const unsigned room = ring.completions_ - ring.Available() - ring.pending_;
            const int      used =
                room ? SubmitGroup(process, ring, count - thread.ring_submitted_, room) : -kBusy;
            if (used < 0) {
                if (!thread.ring_submitted_) {
                    return used;
                }
                break;
            }
            thread.ring_submitted_ += used;
            ring.head_ += used;
            __atomic_store_n(words, ring.head_, __ATOMIC_RELEASE);
        }
    }
    RefreshRingPolls();
    NotifyReadiness(ring, 0);
    if ((args[3] & IORING_ENTER_GETEVENTS) && ring.Available() < args[2]) {
        return kWaitForIo;
    }

    return thread.ring_submitted_;
}

WaitQueue& RingWaitQueue(OpenDescription& file) noexcept {
    return static_cast<Ring&>(file).waiters_;
}

uint16_t RingEvents(OpenDescription& file) noexcept {
    auto&          ring  = static_cast<Ring&>(file);
    const unsigned ready = ring.Available();
    return (ready ? kPollReadMask : 0) |
           (ready + ring.pending_ < ring.completions_ ? kPollWriteMask : 0);
}

/**
 * @brief Defers the work until the current syscall or device update has finished.
 */
void NotifyRingSource(OpenDescription& file) noexcept {
    if (file.ring_source_) {
        Queue(*file.ring_source_);
    }
}

/**
 * @brief Services only changed sources plus descriptors that require sampling.
 * @details Dequeue before transfer so a write can schedule a dependent read. A final
 * removal may reclaim the source. Never follow a link through the completed request.
 */
void RefreshRingPolls() noexcept {
    /*
     * A device owns the page until its used index advances. Collect on the
     * scheduler CPU so a cancelled request never touches a retired address space.
     */
    while (auto* block = CollectBlockRead()) {
        auto& request = *static_cast<RingRequest*>(block->cookie_);
        auto& owner   = *request.owner_;
        auto& ring    = *request.ring_;
        PrepareRingTransfer(owner);
        int result = -kIo;
        if (block->success_ && CheckFileRead(*request.target_, request.length_, *block)) {
            result =
                owner.space_.Write(request.address_, block->bytes_ + block->start_, request.length_)
                    ? static_cast<int>(request.length_)
                    : -kFault;
        }
        request.block_ = nullptr;
        ReleaseDmaFrame(reinterpret_cast<uintptr_t>(block));
        auto* chain = request.next_;
        if (chain && !Broken(request.opcode_, request.flags_, request.length_, result)) {
            request.next_ = nullptr;
            Remove(request, result, true);
            Advance(owner, ring, chain);
        } else {
            Remove(request, result, true);
        }
    }
    for (auto* source = g_sampled; source; source = source->sampled_next_) {
        Queue(*source);
    }
    bool arm = false;
    while (g_ready) {
        auto* request = g_ready->first_;
        Dequeue(*g_ready);
        while (request) {
            auto* next = request->source_next_;
            if (request->block_) {
                request = next;
                continue;
            }

            auto&      target = *request->target_;
            const auto ready  = DescriptionEvents(target, request->mask_, arm);
            int        result = kWaitForIo;
            if (request->opcode_ == IORING_OP_POLL_ADD) {
                if (ready) {
                    result = ready;
                }
            } else if (ready || target.kind_ == DescriptorKind::PIPE_WRITE) {
                /*
                 * Only non-seekable transports can defer. Use the retained open
                 * description, even if the original descriptor number was reused.
                 */
                io_uring_sqe op{};
                op.opcode = request->opcode_;
                op.addr   = request->address_;
                op.len    = request->length_;
                PrepareRingTransfer(*request->owner_);
                result = Fixed(op.opcode) && !request->ring_->buffers_.Contains(
                                                 *request->owner_, request->index_, op.addr, op.len)
                             ? -kFault
                             : Transfer(*request->owner_, target, op);
            }
            if (result != kWaitForIo) {
                auto* chain = request->next_;
                if (chain && !Broken(request->opcode_, request->flags_, request->length_, result)) {
                    auto& ring  = *request->ring_;
                    auto& owner = *request->owner_;

                    /*
                     * Advancing can cancel or complete another request on this source.
                     * Revisit its queue instead of borrowing a potentially stale next.
                     */
                    if (next) {
                        Queue(*target.ring_source_);
                    }
                    request->next_ = nullptr;
                    Remove(*request, result, true);
                    PrepareRingTransfer(owner);
                    Advance(owner, ring, chain);
                    break;
                }
                Remove(*request, result, true);
            }
            request = next;
        }
    }
    if (arm) {
        ArmConsoleInterrupt();
    }
}

/**
 * @brief Invalidates only requests submitted by the retiring address space.
 */
void ForgetRingOwner(Process& process) noexcept {
    while (process.ring_requests_) {
        Remove(*process.ring_requests_, -kCanceled, true);
    }
    while (process.ring_buffers_) {
        process.ring_buffers_->Release();
    }
}

/**
 * @brief Removes only requests referring to the closing open description.
 */
void ForgetRingSource(OpenDescription& file) noexcept {
    while (file.ring_links_) {
        Detach(*file.ring_links_);
    }
    while (file.ring_source_) {
        Remove(*file.ring_source_->first_, -kCanceled, true);
    }
}

}  // namespace XOS::MiniOS::Detail
