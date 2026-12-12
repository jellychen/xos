/**
 * @file io-ring.cc
 * @brief Shared AArch64 I/O rings with bounded completion storage and one-shot poll requests.
 */
#include "process/io-ring.h"
#include "arch/platform.h"
#include "abi/file.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "arch/arm64/physical-pages.h"
#include "fs/file-system.h"
#include "kernel/frame-allocator.h"
#include "process/epoll.h"
#include "process/event-fd.h"
#include "process/event-wait.h"
#include "process/io-wait.h"
#include "process/pipe.h"
#include "process/task.h"
#include "process/ring-area.h"
#include "user/include/sys/io_uring.h"

namespace XOS::MiniOS::Detail {
namespace {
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

    RingArea pages_[3];
    unsigned completions_;
    unsigned size_;
    uint32_t head_;
    uint32_t tail_;
    uint32_t consumed_;
    unsigned pending_;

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
 * @brief One reserved CQ slot and a weak reference detached on final descriptor close.
 */
struct Pending {
    Ring*            ring_;
    OpenDescription* target_;
    Process*         owner_;
    io_uring_sqe     operation_;
    Pending*         next_;
};

constinit KernelObjectPool<Ring>    g_rings;
constinit KernelObjectPool<Pending> g_requests;
constinit Pending*                  g_pending = nullptr;
constinit Pending**                 g_tail    = &g_pending;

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
    NotifyReadiness(ring, kPollReadMask);
    WakeIoWaiters(MultiplexedIoWaitQueue());
}

/**
 * @brief Removes a weak request, optionally returning its reserved completion.
 */
void Remove(Pending*& link, int result, bool publish) noexcept {
    Pending& request = *link;
    link             = request.next_;
    if (!link) {
        g_tail = &link;
    }
    --request.ring_->pending_;
    if (publish) {
        Complete(*request.ring_, request.operation_.user_data, result);
    }
    g_requests.Destroy(request);
}

/**
 * @brief Mappings retain their own frame references after the descriptor disappears.
 */
void Release(OpenDescription& description) noexcept {
    auto& ring = static_cast<Ring&>(description);
    for (Pending** link = &g_pending; *link;) {
        if ((*link)->ring_ == &ring) {
            Remove(*link, 0, false);
        } else {
            link = &(*link)->next_;
        }
    }
    for (auto& region : ring.pages_) {
        region.Release();
    }
    g_rings.Destroy(ring);
}

/**
 * @brief Performs immediately available byte I/O without blocking the submitting thread.
 */
int Transfer(Process& process, OpenDescription& file, const io_uring_sqe& op) noexcept {
    const bool read = op.opcode == IORING_OP_READ;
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
    if (file.kind_ == DescriptorKind::PIPE_READ || file.kind_ == DescriptorKind::PIPE_WRITE) {
        if (read != (file.kind_ == DescriptorKind::PIPE_READ)) {
            return -kBadDescriptor;
        }
        const IoVector vector{op.addr, op.len};
        return TransferPipe(process, file, &vector, 1, op.len);
    }
    if (file.kind_ == DescriptorKind::EVENT || file.kind_ == DescriptorKind::TIMER) {
        return TransferEventFd(process, file, op.addr, op.len, read);
    }
    return -kUnsupported;
}

/**
 * @brief Captures the SQE so the submission slot can be reused immediately.
 * @return The internal deferred marker or an allocation error.
 */
int Defer(Process& owner, Ring& ring, OpenDescription& file, const io_uring_sqe& op) noexcept {
    auto* request = g_requests.Create();
    if (!request) {
        return -kNoMemory;
    }
    *request = {&ring, &file, &owner, op, nullptr};
    *g_tail  = request;
    g_tail   = &request->next_;
    ++ring.pending_;
    return kWaitForIo;
}

/**
 * @brief Runs an independent operation or reserves one deferred completion.
 */
int Submit(Process& process, Ring& ring, const io_uring_sqe& op) noexcept {
    if (op.flags || op.personality || op.ioprio) {
        return -kUnsupported;
    }
    if (op.opcode == IORING_OP_NOP) {
        return 0;
    }
    if (op.opcode == IORING_OP_POLL_REMOVE || op.opcode == IORING_OP_ASYNC_CANCEL) {
        if (op.rw_flags) {
            return -kUnsupported;
        }
        for (Pending** link = &g_pending; *link; link = &(*link)->next_) {
            if ((*link)->ring_ == &ring && (*link)->operation_.user_data == op.addr &&
                (op.opcode == IORING_OP_ASYNC_CANCEL ||
                 (*link)->operation_.opcode == IORING_OP_POLL_ADD)) {
                Remove(*link, -kCanceled, true);
                return 0;
            }
        }
        return -kNoEntry;
    }
    if (op.opcode != IORING_OP_READ && op.opcode != IORING_OP_WRITE &&
        op.opcode != IORING_OP_FSYNC && op.opcode != IORING_OP_POLL_ADD) {
        return -kUnsupported;
    }
    Descriptor* slot = ResolveDescriptor(process, op.fd);
    if (!slot) {
        return -kBadDescriptor;
    }
    auto& file = *slot->Get();
    if (op.opcode == IORING_OP_POLL_ADD) {
        if (op.len || op.poll32_events > UINT16_MAX || &file == &ring) {
            return -kUnsupported;
        }
        bool arm = false;
        if (const auto events = DescriptionEvents(file, op.poll_events, arm)) {
            return events;
        }
        return Defer(process, ring, file, op);
    }
    if (op.opcode == IORING_OP_FSYNC) {
        const uint64_t args[] = {static_cast<uint64_t>(op.fd), 0, 0, 0, 0, 0};
        return op.rw_flags ? -kUnsupported : DispatchFile(process, Syscall::FSYNC, args);
    }
    const int result = Transfer(process, file, op);
    return result == kWaitForIo ? Defer(process, ring, file, op) : result;
}
}  // namespace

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
            // Account for requests still awaiting a producer before consuming an SQ slot.
            if (ring.Available() + ring.pending_ >= ring.completions_) {
                if (!thread.ring_submitted_) {
                    return -kBusy;
                }
                break;
            }
            const auto     offset = kData + (ring.head_ & (ring.size_ - 1)) * sizeof(uint32_t);
            const unsigned index  = __atomic_load_n(
                reinterpret_cast<uint32_t*>(ring.pages_[0].At(offset)), __ATOMIC_RELAXED);
            if (index >= ring.size_) {
                __atomic_add_fetch(words + 5, 1u, __ATOMIC_RELAXED);
            } else {
                const io_uring_sqe op = *reinterpret_cast<const io_uring_sqe*>(
                    ring.pages_[2].At(index * sizeof(io_uring_sqe)));
                const int result = Submit(process, ring, op);
                if (result != kWaitForIo) {
                    Complete(ring, op.user_data, result);
                }
            }
            ++thread.ring_submitted_;
            __atomic_store_n(words, ++ring.head_, __ATOMIC_RELEASE);
        }
    }
    RefreshRingPolls();
    NotifyReadiness(ring, 0);
    if ((args[3] & IORING_ENTER_GETEVENTS) && ring.Available() < args[2]) {
        return kWaitForIo;
    }
    return thread.ring_submitted_;
}

uint16_t RingEvents(OpenDescription& file) noexcept {
    auto&          ring  = static_cast<Ring&>(file);
    const unsigned ready = ring.Available();
    return (ready ? kPollReadMask : 0) |
           (ready + ring.pending_ < ring.completions_ ? kPollWriteMask : 0);
}

/**
 * @brief Services poll and blocking data requests in submission order.
 * @details Revisit earlier waiters after a transfer changes pipe or counter readiness.
 * Each additional pass consumes at least one outstanding completion reservation.
 */
void RefreshRingPolls() noexcept {
    bool arm = false;
    bool progress;
    do {
        progress = false;
        for (Pending** link = &g_pending; *link;) {
            auto&       request = **link;
            const auto& op      = request.operation_;
            const bool  poll    = op.opcode == IORING_OP_POLL_ADD;
            const auto mask = poll ? op.poll_events
                                   : (op.opcode == IORING_OP_READ ? kPollReadMask : kPollWriteMask);
            const auto ready  = DescriptionEvents(*request.target_, mask, arm);
            int        result = kWaitForIo;
            if (poll && ready) {
                result = ready;
            } else if (!poll && (ready || request.target_->kind_ == DescriptorKind::PIPE_WRITE)) {
                PrepareRingTransfer(*request.owner_);
                result = Transfer(*request.owner_, *request.target_, op);
            }
            if (result != kWaitForIo) {
                Remove(*link, result, true);
                progress = true;
            } else {
                link = &request.next_;
            }
        }
    } while (progress && g_pending);
    if (arm) {
        ArmConsoleInterrupt();
    }
}

/**
 * @brief Invalidates requests before a process relinquishes its address space.
 */
void ForgetRingOwner(Process& process) noexcept {
    for (Pending** link = &g_pending; *link;) {
        if ((*link)->owner_ == &process) {
            Remove(*link, -kCanceled, true);
        } else {
            link = &(*link)->next_;
        }
    }
}

void ForgetRingSource(OpenDescription& file) noexcept {
    for (Pending** link = &g_pending; *link;) {
        if ((*link)->target_ == &file) {
            Remove(*link, -kCanceled, true);
        } else {
            link = &(*link)->next_;
        }
    }
}
}  // namespace XOS::MiniOS::Detail
