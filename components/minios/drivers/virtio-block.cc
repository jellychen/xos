/**
 * @file virtio-block.cc
 * @brief Independent VirtIO block FIFOs with interrupt-driven scheduler wakeups.
 */

#include "drivers/virtio-block.h"

#include "arch/arm64/clock.h"
#include "arch/arm64/smp.h"
#include "drivers/dma.h"
#include "kernel/frame-allocator.h"
#include "kernel/console.h"
#include "process/profile.h"

#include "drivers/virtio-mmio.h"
#include "arch/entry.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Each transport queue owns a descriptor chain and a software backlog.
 */
constexpr unsigned kEntries = 8;
constexpr uint32_t kRead    = 0;
constexpr uint32_t kWrite   = 1;
constexpr uint32_t kFlush   = 4;

/**
 * @brief Descriptor encoding for the modern VirtIO split queue.
 */
struct Descriptor {
    /**
     * @brief Identity-mapped physical address.
     */
    uint64_t address_;

    /**
     * @brief Byte size of the referenced buffer.
     */
    uint32_t size_;

    /**
     * @brief Chaining and write permission bits.
     */
    uint16_t flags_;

    /**
     * @brief Next descriptor index when chained.
     */
    uint16_t next_;
};

/**
 * @brief One device queue. Only the boot CPU mutates software links.
 */
class BlockQueue {
public:

    /**
     * @brief Circular dispatch list, active list and queue selector.
     */
    BlockQueue* next_;

    /**
     * @brief Next queue with outstanding device work.
     */
    BlockQueue* busy_;

    /**
     * @brief Hardware queue number used for notifications.
     */
    unsigned index_;

    /**
     * @brief Successful asynchronous DMA completions, excluding sync traffic.
     */
    uint32_t completed_;

    /**
     * @brief In-flight read followed by pending FIFO entries.
     */
    BlockRead* first_;

    /**
     * @brief Insertion slot after the last pending read.
     */
    BlockRead** tail_;

    /**
     * @brief Counter timestamp for device latency accounting.
     */
    uint64_t begin_;

    /**
     * @brief DMA state private to this queue, including event index padding.
     */
    alignas(16) Descriptor descriptors_[kEntries];

    /**
     * @brief Available ring shared with the block device.
     */
    volatile uint16_t avail_[3 + kEntries];

    /**
     * @brief Completion ring updated by the block device.
     */
    volatile uint32_t used_[2 + kEntries * 2];

    /**
     * @brief Device request type and starting sector in wire layout.
     */
    uint64_t header_[2];

    /**
     * @brief Device completion code, zero indicates success.
     */
    volatile uint8_t status_;
};

constinit uintptr_t                    g_base     = 0;
constinit uint64_t                     g_capacity = 0;
constinit BlockQueue                   g_primary{};
constinit KernelObjectPool<BlockQueue> g_queues;
constinit BlockQueue*                  g_cursor   = nullptr;
constinit BlockQueue*                  g_active   = nullptr;
constinit BlockRead*                   g_done     = nullptr;
constinit BlockRead**                  g_doneTail = &g_done;

/**
 * @brief Registers a queue address as two 32-bit MMIO words.
 * @param port Address of the low MMIO register.
 * @param pointer Identity-mapped DMA buffer.
 */
void WriteAddress(uintptr_t port, const volatile void* pointer) noexcept {
    const uintptr_t value = reinterpret_cast<uintptr_t>(pointer);
    Mmio32(port)          = static_cast<uint32_t>(value);
    Mmio32(port + 4)      = static_cast<uint32_t>(value >> 32);
}

/**
 * @brief Publishes one descriptor chain without waiting for an interrupt.
 * @param queue Idle transport queue.
 * @param type Read, write or flush.
 * @param sector First sector.
 * @param buffer DMA storage until completion.
 * @param bytes Transfer size or zero for flush.
 */
void Start(
    BlockQueue& queue,
    uint32_t    type,
    uint64_t    sector,
    void*       buffer,
    uint32_t    bytes) noexcept {
    queue.begin_          = g_profile ? CounterNow() : 0;
    queue.header_[0]      = type;
    queue.header_[1]      = sector;
    queue.status_         = 255;
    const uint16_t status = bytes ? 2 : 1;
    queue.descriptors_[0] = {
        reinterpret_cast<uintptr_t>(queue.header_), sizeof(queue.header_), 1, 1};
    if (bytes) {
        queue.descriptors_[1] = {
            reinterpret_cast<uintptr_t>(buffer),
            bytes,
            static_cast<uint16_t>(type == kRead ? 3 : 1),
            status};
    }
    queue.descriptors_[status]        = {reinterpret_cast<uintptr_t>(&queue.status_), 1, 2, 0};
    const uint16_t next               = queue.avail_[1];
    queue.avail_[2 + next % kEntries] = 0;
    asm volatile("dmb sy" ::: "memory");
    queue.avail_[1] = next + 1;
    asm volatile("dmb sy" ::: "memory");
    Mmio32(g_base + 0x50) = queue.index_;
}

/**
 * @brief Checks the used index before consuming status or DMA data.
 * @param queue Queue with one published request.
 * @return True once the device has released the chain.
 */
bool Finished(BlockQueue& queue) noexcept {
    if (static_cast<uint16_t>(queue.used_[0] >> 16) != queue.avail_[1]) {
        return false;
    }
    asm volatile("dmb sy" ::: "memory");
    if (queue.begin_) {
#if MINIOS_MODULE_profile
        RecordDeviceLatency(queue.begin_, queue.status_ != 0);
#endif
    }
    return true;
}

/**
 * @brief Consumes one DMA completion and skips cancelled work before dispatch.
 * @param link Incoming active list link.
 * @param resume Whether to dispatch the next queued read immediately.
 */
void Retire(BlockQueue** link, bool resume) noexcept {
    auto& queue    = **link;
    auto* read     = queue.first_;
    queue.first_   = read->next_;
    read->success_ = queue.status_ == 0;
    if (read->success_) {
        ++queue.completed_;
    }
    read->next_ = nullptr;
    *g_doneTail = read;
    g_doneTail  = &read->next_;
    while (queue.first_ && !queue.first_->cookie_) {
        auto* cancelled = queue.first_;
        queue.first_    = cancelled->next_;
        ReleaseDmaFrame(reinterpret_cast<uintptr_t>(cancelled));
    }
    if (auto* next = queue.first_) {
        if (resume) {
            Start(queue, kRead, next->sector_, next->bytes_, next->sectors_ * kSectorBytes);
        }
    } else {
        *link       = queue.busy_;
        queue.busy_ = nullptr;
        queue.tail_ = &queue.first_;
    }
}

/**
 * @brief Borrows the primary queue after at most one outstanding read.
 * @param type Read, write or flush.
 * @param sector Starting sector.
 * @param buffer Optional data buffer.
 * @param bytes Byte count.
 * @return True for device success.
 */
bool Submit(uint32_t type, uint64_t sector, void* buffer, uint32_t bytes) noexcept {
    if (!g_base) {
        return false;
    }
    if (g_primary.first_) {
        while (!Finished(g_primary)) {
            MiniOSWaitForInterrupt();
        }
        auto** link = &g_active;
        while (*link != &g_primary) {
            link = &(*link)->busy_;
        }
        Retire(link, false);
    }
    Start(g_primary, type, sector, buffer, bytes);
    while (!Finished(g_primary)) {
        MiniOSWaitForInterrupt();
    }
    const bool success = g_primary.status_ == 0;
    if (auto* next = g_primary.first_) {
        Start(g_primary, kRead, next->sector_, next->bytes_, next->sectors_ * kSectorBytes);
    }
    return success;
}

/**
 * @brief Clears the published disk identity after DMA stops.
 * @param device Released transport.
 */
void ReleaseDisk(Device&) noexcept {
    g_base     = 0;
    g_capacity = 0;
    while (g_active) {
        g_active->status_ = 255;
        Retire(&g_active, false);
    }
    if (g_cursor) {
        while (g_primary.next_ != &g_primary) {
            auto* extra     = g_primary.next_;
            g_primary.next_ = extra->next_;
            g_queues.Destroy(*extra);
        }
    }
    g_cursor = nullptr;
    new (&g_primary) BlockQueue{};
}

/**
 * @brief Configures a split ring on a selected device queue.
 * @param base MMIO window.
 * @param queue Zeroed DMA state.
 * @param index Hardware queue number.
 * @return True when the transport accepts the queue depth.
 */
bool Configure(uintptr_t base, BlockQueue& queue, unsigned index) noexcept {
    Mmio32(base + 0x30) = index;
    if (Mmio32(base + 0x34) < kEntries) {
        return false;
    }

    queue.index_        = index;
    queue.tail_         = &queue.first_;
    Mmio32(base + 0x38) = kEntries;
    WriteAddress(base + 0x80, queue.descriptors_);
    WriteAddress(base + 0x90, queue.avail_);
    WriteAddress(base + 0xa0, queue.used_);
    asm volatile("dmb sy" ::: "memory");
    Mmio32(base + 0x44) = 1;
    return true;
}

/**
 * @brief Negotiates optional multiple queues and falls back under memory pressure.
 * @param device Enumerated block transport.
 * @return Whether the disk can serve the filesystem.
 */
ProbeResult ProbeDisk(Device& device) noexcept {
    constexpr uint32_t flush    = 1 << 9;
    constexpr uint32_t readOnly = 1 << 5;
    uint32_t           multi    = 1 << 12;
    const uintptr_t    base     = device.Resource().base_;
    if (g_base || !device.Manage(ReleaseDisk) || !BeginVirtio(device, flush, readOnly, &multi)) {
        return ProbeResult::REJECT;
    }
    g_capacity = Mmio32(base + 0x100) | (static_cast<uint64_t>(Mmio32(base + 0x104)) << 32);
    if (!g_capacity || !Configure(base, g_primary, 0)) {
        return ProbeResult::REJECT;
    }
    g_cursor = g_primary.next_ = &g_primary;
    auto*          tail        = &g_primary;
    const unsigned offered     = multi ? Mmio32(base + 0x120) >> 16 : 1;
    for (unsigned i = 1; i < offered && i < CpuCount(); ++i) {
        auto* queue = g_queues.Create();
        if (!queue) {
            break;
        }
        if (!Configure(base, *queue, i)) {
            g_queues.Destroy(*queue);
            break;
        }

        queue->next_ = &g_primary;
        tail->next_  = queue;
        tail         = queue;
    }
    g_base = base;
    StartVirtio(device);
    return ProbeResult::BOUND;
}

}  // namespace

/**
 * @brief Appends one exclusive page to a queue, kicking only idle hardware.
 * @param read Initialized sector range with a consumer cookie.
 * @return True after transferring ownership.
 */
bool QueueBlockRead(BlockRead& read) noexcept {
    if (!g_cursor || !read.cookie_ || !read.sectors_ ||
        read.sectors_ > sizeof(read.bytes_) / kSectorBytes || read.sector_ >= g_capacity ||
        read.sectors_ > g_capacity - read.sector_) {
        return false;
    }

    auto& queue     = *g_cursor;
    g_cursor        = queue.next_;
    read.next_      = nullptr;
    const bool idle = !queue.first_;
    *queue.tail_    = &read;
    queue.tail_     = &read.next_;
    if (idle) {
        queue.busy_ = g_active;
        g_active    = &queue;
        Start(queue, kRead, read.sector_, read.bytes_, read.sectors_ * kSectorBytes);
    }
    return true;
}

/**
 * @brief Reaps all active queues following a shared interrupt or scheduler pass.
 * @return First completed page with a live consumer, or null.
 */
BlockRead* CollectBlockRead() noexcept {
    for (;;) {
        if (!g_done) {
            auto** link = &g_active;
            while (*link) {
                auto* queue = *link;
                if (Finished(*queue)) {
                    Retire(link, true);
                }
                if (*link == queue) {
                    link = &queue->busy_;
                }
            }
        }
        auto* read = g_done;
        if (!read) {
            return nullptr;
        }
        g_done = read->next_;
        if (!g_done) {
            g_doneTail = &g_done;
        }
        if (read->cookie_) {
            return read;
        }
        ReleaseDmaFrame(reinterpret_cast<uintptr_t>(read));
    }
}

/**
 * @brief Prints successful asynchronous completions in hardware queue order.
 */
void PrintBlockQueues() noexcept {
    WriteText("block completions");
    if (g_cursor) {
        auto* queue = &g_primary;
        do {
            WriteCharacter(' ');
            WriteNumber(queue->completed_);
            queue = queue->next_;
        } while (queue != &g_primary);
    }
    WriteCharacter('\n');
}

/**
 * @brief Device ID 2 identifies a block transport.
 */
constinit const Driver kVirtioBlock{"virtio-blk", 2, ProbeDisk, nullptr, AcknowledgeVirtio};

/**
 * @brief Reports the number of addressable sectors.
 */
uint64_t GetBlockCapacity() noexcept {
    return g_capacity;
}

/**
 * @brief Validates a disk transfer before publishing it to the DMA queue.
 * @param sector Beginning of the requested extent.
 * @param buffer Identity-mapped, full-sector transfer buffer.
 * @param count Sector count.
 * @param write True for a write.
 * @return True if the request completed successfully.
 */
bool TransferBlocks(uint64_t sector, void* buffer, unsigned count, bool write) noexcept {
    if (buffer == nullptr || count == 0 || sector >= g_capacity || count > g_capacity - sector ||
        count > UINT32_MAX / kSectorBytes) {
        return false;
    }

    return Submit(write ? kWrite : kRead, sector, buffer, count * kSectorBytes);
}

/**
 * @brief Requests persistence of completed writes.
 */
bool FlushBlockDevice() noexcept {
    return Submit(kFlush, 0, nullptr, 0);
}

}  // namespace XOS::MiniOS::Detail
