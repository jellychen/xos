/**
 * @file virtio-input.cc
 * @brief Modern VirtIO-MMIO split event queues with interrupt notification.
 */

#include "drivers/virtio-input.h"

#include "arch/arm64/mmu.h"
#include "drivers/dma.h"
#include "kernel/placement.h"
#include "drivers/virtio-mmio.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Keyboard and tablet event rings.
 */
constexpr unsigned kSupportedDevices = 2;
constexpr unsigned kQueueSize        = 64;

/*
 * MMIO register offsets in bytes.
 */
constexpr uintptr_t kQueueSelect      = 0x030;
constexpr uintptr_t kQueueMax         = 0x034;
constexpr uintptr_t kQueueCount       = 0x038;
constexpr uintptr_t kQueueReady       = 0x044;
constexpr uintptr_t kQueueNotify      = 0x050;
constexpr uintptr_t kQueueDescriptors = 0x080;
constexpr uintptr_t kQueueAvailable   = 0x090;
constexpr uintptr_t kQueueUsed        = 0x0a0;

/**
 * @brief VirtIO split-queue descriptor with a writable event buffer.
 */
struct Descriptor {
    /**
     * @brief Guest physical event address.
     */
    uint64_t address_;

    /**
     * @brief Writable event buffer length in bytes.
     */
    uint32_t length_;

    /**
     * @brief Device write permission.
     */
    uint16_t flags_;

    /**
     * @brief Unused next descriptor index.
     */
    uint16_t next_;
};

static_assert(sizeof(Descriptor) == 16);

/**
 * @brief Writes a physical address into a pair of VirtIO MMIO registers.
 * @param port Low-address MMIO register.
 * @param memory Borrowed, identity-mapped DMA storage.
 */
void WriteAddress(uintptr_t port, const volatile void* memory) noexcept {
    const uint64_t address = reinterpret_cast<uintptr_t>(memory);
    Mmio32(port)           = static_cast<uint32_t>(address);
    Mmio32(port + 4)       = static_cast<uint32_t>(address >> 32);
}

/**
 * @brief Reusable guest memory and transport state for one event queue.
 */
class InputQueue {
public:

    /**
     * @brief Posts writable event buffers on a negotiated device.
     * @param device Modern input transport.
     * @return Whether the ring is operational.
     */
    bool Initialize(Device& device) noexcept {
        const uintptr_t base        = device.Resource().base_;
        Mmio32(base + kQueueSelect) = 0;
        const unsigned capacity     = Mmio32(base + kQueueMax);
        if (capacity < 32) {
            return false;
        }

        /*
         * Each available descriptor is independent and owns one eight-byte device-write buffer.
         */
        size_ = capacity >= kQueueSize ? kQueueSize : 32;
        for (unsigned index = 0; index < size_; ++index) {
            descriptions_[index] = {
                reinterpret_cast<uintptr_t>(&events_[index]), sizeof(InputEvent), 2, 0};
            available_[2 + index] = index;
        }
        available_[1]              = size_;
        Mmio32(base + kQueueCount) = size_;
        WriteAddress(base + kQueueDescriptors, descriptions_);
        WriteAddress(base + kQueueAvailable, available_);
        WriteAddress(base + kQueueUsed, used_);
        asm volatile("dmb sy" ::: "memory");
        Mmio32(base + kQueueReady) = 1;
        base_                      = base;
        StartVirtio(device);
        Mmio32(base + kQueueNotify) = 0;
        return true;
    }

    /**
     * @brief Reads a bounded batch of complete events into kernel-owned memory.
     * @param events Destination for a batch.
     * @param capacity Maximum count to consume without discarding unread events.
     * @return Number of events copied.
     */
    unsigned Read(InputEvent* events, unsigned capacity) noexcept {
        if (base_ == 0 || capacity == 0) {
            return 0;
        }

        /*
         * The used header's high half is an independently published 16-bit index.
         */
        const auto     published = static_cast<uint16_t>(used_[0] >> 16);
        const uint16_t available = static_cast<uint16_t>(published - consumed_);
        if (available == 0 || available > size_) {
            return 0;
        }
        asm volatile("dmb sy" ::: "memory");

        unsigned count    = 0;
        uint16_t recycled = available_[1];
        while (consumed_ != published && count < capacity) {
            const unsigned slot   = consumed_++ & (size_ - 1);
            const uint32_t index  = used_[1 + slot * 2];
            const uint32_t length = used_[2 + slot * 2];
            if (index >= size_) {
                continue;
            }
            if (length == sizeof(InputEvent)) {
                const volatile InputEvent& event = events_[index];
                events[count++]                  = {event.type_, event.code_, event.value_};
            }
            available_[2 + (recycled++ & (size_ - 1))] = static_cast<uint16_t>(index);
        }
        asm volatile("dmb sy" ::: "memory");
        available_[1] = recycled;
        asm volatile("dmb sy" ::: "memory");
        Mmio32(base_ + kQueueNotify) = 0;
        return count;
    }

private:

    /**
     * @brief Transport base, or zero for an unused queue.
     */
    uintptr_t base_;

    /**
     * @brief Cursor in the device-written completion ring.
     */
    uint16_t consumed_;

    /**
     * @brief Size of the negotiated split queue, either 32 or 64 entries.
     */
    unsigned size_;

    /**
     * @brief Driver-owned DMA descriptor table.
     */
    alignas(16) Descriptor descriptions_[kQueueSize];

    /**
     * @brief Flags, index and descriptor IDs.
     */
    alignas(2) volatile uint16_t available_[2 + kQueueSize];

    /**
     * @brief Header and device completions.
     */
    alignas(4) volatile uint32_t used_[1 + kQueueSize * 2];

    /**
     * @brief Buffers written by the VirtIO device.
     */
    volatile InputEvent events_[kQueueSize];
};

/**
 * @brief Active input queues and round-robin cursor.
 */
constinit InputQueue* g_input[kSupportedDevices]{};
constinit unsigned    g_next_queue = 0;

/**
 * @brief Unlinks an input queue after its transport has stopped.
 * @param device Instance borrowing one physical page.
 */
void ReleaseInput(Device& device) noexcept {
    for (auto& queue : g_input) {
        if (queue == device.Data()) {
            queue->~InputQueue();
            ReleaseDmaFrame(reinterpret_cast<uintptr_t>(queue));
            queue = nullptr;
            break;
        }
    }
}

/**
 * @brief Allocates one independent event ring per attached device.
 * @param device Keyboard or tablet transport.
 * @return Whether a free queue could be started.
 */
ProbeResult ProbeInput(Device& device) noexcept {
    static_assert(sizeof(InputQueue) <= kUserPage);
    for (auto& queue : g_input) {
        if (queue) {
            continue;
        }

        const uintptr_t page = ClaimDmaFrame();
        if (!page) {
            return ProbeResult::DEFER;
        }
        if (!device.Manage(ReleaseInput)) {
            ReleaseDmaFrame(page);
            return ProbeResult::REJECT;
        }
        queue = new (reinterpret_cast<void*>(page)) InputQueue[1]{};
        device.SetData(queue);
        return BeginVirtio(device) && queue->Initialize(device) ? ProbeResult::BOUND
                                                                : ProbeResult::REJECT;
    }
    return ProbeResult::REJECT;
}

}  // namespace

/**
 * @brief Device ID 18 supports multiple independent event queues.
 */
constinit const Driver kVirtioInput{"virtio-input", 18, ProbeInput, nullptr, AcknowledgeVirtio};

/**
 * @brief Reports whether any input transport has a live queue.
 * @return True for at least one attached device.
 */
bool HasVirtioInput() noexcept {
    for (const auto* queue : g_input) {
        if (queue) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Reads pending events from the initialized input queues.
 * @param events Writable event buffer.
 * @param capacity Maximum copied count.
 * @return Events copied before the device ring is recycled.
 */
unsigned ReadVirtioInput(InputEvent* events, unsigned capacity) noexcept {
    unsigned count = 0;
    for (unsigned index = 0; index < kSupportedDevices; ++index) {
        InputQueue* queue = g_input[(g_next_queue + index) % kSupportedDevices];
        if (queue && count < capacity) {
            count += queue->Read(events + count, capacity - count);
        }
    }
    g_next_queue = (g_next_queue + 1) % kSupportedDevices;
    return count;
}

}  // namespace XOS::MiniOS::Detail
