/**
 * @file virtio-input.cc
 * @brief Modern VirtIO-MMIO split event queues with interrupt notification.
 */

#include "drivers/virtio-input.h"

#include "arch/arm-common/virt-interrupt.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {
namespace {

// QEMU virt MMIO transports and their corresponding GIC interrupt IDs.
constexpr uintptr_t kTransportBase    = 0x0a000000;
constexpr unsigned  kTransportStride  = 0x200;
constexpr unsigned  kTransportCount   = 32;
constexpr unsigned  kFirstInterrupt   = 48;
constexpr unsigned  kSupportedDevices = 2;
constexpr unsigned  kQueueSize        = 64;

// MMIO register offsets in bytes.
constexpr uintptr_t kMagic                = 0x000;
constexpr uintptr_t kVersion              = 0x004;
constexpr uintptr_t kDevice               = 0x008;
constexpr uintptr_t kFeatures             = 0x010;
constexpr uintptr_t kFeaturesSelect       = 0x014;
constexpr uintptr_t kDriverFeatures       = 0x020;
constexpr uintptr_t kDriverFeaturesSelect = 0x024;
constexpr uintptr_t kQueueSelect          = 0x030;
constexpr uintptr_t kQueueMax             = 0x034;
constexpr uintptr_t kQueueCount           = 0x038;
constexpr uintptr_t kQueueReady           = 0x044;
constexpr uintptr_t kQueueNotify          = 0x050;
constexpr uintptr_t kInterruptStatus      = 0x060;
constexpr uintptr_t kInterruptAck         = 0x064;
constexpr uintptr_t kStatus               = 0x070;
constexpr uintptr_t kQueueDescriptors     = 0x080;
constexpr uintptr_t kQueueAvailable       = 0x090;
constexpr uintptr_t kQueueUsed            = 0x0a0;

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
     * @brief Negotiates a modern transport and posts writable event buffers to queue 0.
     * @param base MMIO base address of the selected transport.
     * @param interrupt Interrupt ID dedicated to this transport.
     * @return True when the device accepted a populated event queue.
     */
    bool Initialize(uintptr_t base, unsigned interrupt) noexcept {
        // ACKNOWLEDGE and DRIVER establish ownership before negotiating VERSION_1.
        Mmio32(base + kStatus)         = 0;
        Mmio32(base + kStatus)         = 3;
        Mmio32(base + kFeaturesSelect) = 1;
        if ((Mmio32(base + kFeatures) & 1u) == 0) {
            Mmio32(base + kStatus) = 0x80;
            return false;
        }

        Mmio32(base + kDriverFeaturesSelect) = 0;
        Mmio32(base + kDriverFeatures)       = 0;
        Mmio32(base + kDriverFeaturesSelect) = 1;
        Mmio32(base + kDriverFeatures)       = 1;
        Mmio32(base + kStatus)               = 11;
        Mmio32(base + kQueueSelect)          = 0;
        const unsigned capacity              = Mmio32(base + kQueueMax);
        if ((Mmio32(base + kStatus) & 8u) == 0 || capacity < 32) {
            Mmio32(base + kStatus) = 0x80;
            return false;
        }

        // Each available descriptor is independent and owns one eight-byte device-write buffer.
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
        Mmio32(base + kStatus)     = 15;
        base_                      = base;
        interrupt_                 = interrupt;
        EnableVirtInterrupt(interrupt);
        Mmio32(base + kQueueNotify) = 0;
        return true;
    }

    /**
     * @brief Tests whether an IRQ belongs to this transport.
     * @param interrupt Active GIC interrupt ID.
     * @return True for this initialized queue.
     */
    bool OwnsInterrupt(unsigned interrupt) const noexcept {
        return base_ != 0 && interrupt == interrupt_;
    }

    /**
     * @brief Clears the interrupt status after matching the GIC interrupt.
     */
    void Acknowledge() const noexcept {
        Mmio32(base_ + kInterruptAck) = Mmio32(base_ + kInterruptStatus);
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
        // The used header's high half is an independently published 16-bit index.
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
     * @brief GIC interrupt routed to this transport.
     */
    unsigned interrupt_;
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

constinit InputQueue g_input[kSupportedDevices]{};
constinit unsigned   g_next_queue = 0;

}  // namespace

/**
 * @brief Starts up to two modern VirtIO input devices.
 * @return True if at least one device was initialized.
 */
bool InitializeVirtioInput() noexcept {
    unsigned found = 0;
    for (unsigned slot = 0; slot < kTransportCount && found < kSupportedDevices; ++slot) {
        const uintptr_t base = kTransportBase + slot * kTransportStride;
        if (Mmio32(base + kMagic) == 0x74726976 && Mmio32(base + kVersion) == 2 &&
            Mmio32(base + kDevice) == 18 &&
            g_input[found].Initialize(base, kFirstInterrupt + slot)) {
            ++found;
        }
    }
    return found != 0;
}

/**
 * @brief Clears an active input interrupt at the device.
 * @param interrupt Active GIC interrupt ID.
 * @return True when an input queue matched.
 */
bool AcknowledgeVirtioInput(unsigned interrupt) noexcept {
    for (const InputQueue& queue : g_input) {
        if (queue.OwnsInterrupt(interrupt)) {
            queue.Acknowledge();
            return true;
        }
    }
    return false;
}

/**
 * @brief Checks IRQ ownership after the platform has acknowledged an IRQ.
 * @param interrupt Active GIC interrupt ID.
 * @return True for an input device.
 */
bool IsVirtioInputInterrupt(unsigned interrupt) noexcept {
    for (const InputQueue& queue : g_input) {
        if (queue.OwnsInterrupt(interrupt)) {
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
        InputQueue& queue = g_input[(g_next_queue + index) % kSupportedDevices];
        count += queue.Read(events + count, capacity - count);
    }
    g_next_queue = (g_next_queue + 1) % kSupportedDevices;
    return count;
}

}  // namespace XOS::MiniOS::Detail
