/**
 * @file virtio-net.cc
 * @brief Bounded modern VirtIO-MMIO Ethernet TX and RX split queues.
 */

#include "drivers/virtio-net.h"

#include "arch/arm-common/virt-interrupt.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {
namespace {

// Arm virt provides 32 MMIO transports at 512-byte intervals and SPIs 16 through 47.
constexpr uintptr_t kTransport  = 0x0a000000;
constexpr unsigned  kSlotCount  = 32;
constexpr unsigned  kFirstIrq   = 48;
constexpr size_t    kSlots      = 8;
constexpr size_t    kHeader     = 12;
constexpr size_t    kFrameLimit = 1514;
constexpr size_t    kBufferSize = 1536;

/**
 * @brief Device-visible split-queue descriptor.
 */
struct Descriptor {
    /**
     * @brief Guest physical memory address.
     */
    uint64_t address_;
    /**
     * @brief Number of bytes advertised.
     */
    uint32_t count_;
    /**
     * @brief Device write flag for RX.
     */
    uint16_t flags_;
    /**
     * @brief Unused chaining field.
     */
    uint16_t next_;
};

/**
 * @brief One DMA ring and its independent packet buffers.
 */
class PacketQueue {
public:

    /**
     * @brief Registers this queue's addresses and prepares its descriptors.
     * @param base VirtIO MMIO base address.
     * @param number Zero for receive or one for transmit.
     * @return True when the device supports the requested queue size.
     */
    bool Initialize(uintptr_t base, unsigned number) noexcept {
        Mmio32(base + 0x30) = number;
        if (Mmio32(base + 0x34) < kSlots) {
            return false;
        }
        base_   = base;
        number_ = number;
        for (unsigned index = 0; index < kSlots; ++index) {
            descriptors_[index] = {
                reinterpret_cast<uintptr_t>(&buffers_[index][0]),
                kBufferSize,
                static_cast<uint16_t>(number == 0 ? 2 : 0),
                0};
            if (number == 0) {
                Ring(index);
            }
        }
        Mmio32(base + 0x38) = kSlots;
        SetAddress(0x80, descriptors_);
        SetAddress(0x90, available_);
        SetAddress(0xa0, used_);
        Barrier();
        Mmio32(base + 0x44) = 1;
        return true;
    }

    /**
     * @brief Notifies the device of fully published descriptors.
     */
    void Notify() const noexcept {
        Barrier();
        Mmio32(base_ + 0x50) = number_;
    }

    /**
     * @brief Recycles RX buffers after dispatching complete frames.
     * @param receive Callback consuming a kernel-owned frame copy.
     */
    void Receive(void (*receive)(const uint8_t*, size_t) noexcept) noexcept {
        const uint16_t published = Published();
        bool           recycle   = false;
        while (consumed_ != published) {
            const unsigned slot   = consumed_++ % kSlots;
            const uint32_t index  = used_[1 + slot * 2];
            const uint32_t length = used_[2 + slot * 2];
            if (index >= kSlots) {
                continue;
            }
            if (length >= kHeader && length <= kHeader + kFrameLimit) {
                uint8_t frame[kFrameLimit];
                for (size_t byte = kHeader; byte < length; ++byte) {
                    frame[byte - kHeader] = buffers_[index][byte];
                }
                receive(frame, length - kHeader);
            }
            Ring(index);
            recycle = true;
        }
        if (recycle) {
            Notify();
        }
    }

    /**
     * @brief Queues a frame once a device-readable TX buffer is available.
     * @param frame Borrowed data to copy.
     * @param length Frame length excluding the VirtIO header.
     * @return True if queued.
     */
    bool Send(const uint8_t* frame, size_t length) noexcept {
        const uint16_t published = Published();
        while (consumed_ != published) {
            const uint32_t index = used_[1 + (consumed_++ % kSlots) * 2];
            if (index < kSlots) {
                in_flight_[index] = false;
            }
        }

        for (unsigned index = 0; index < kSlots; ++index) {
            if (in_flight_[index]) {
                continue;
            }
            size_t byte = 0;
            for (; byte < kHeader; ++byte) {
                buffers_[index][byte] = 0;
            }
            for (; byte < kHeader + length; ++byte) {
                buffers_[index][byte] = frame[byte - kHeader];
            }
            for (; byte < kHeader + 60; ++byte) {
                buffers_[index][byte] = 0;
            }
            descriptors_[index].count_ = byte;
            in_flight_[index]          = true;
            Ring(index);
            Notify();
            return true;
        }
        return false;
    }

private:

    /**
     * @brief Orders DMA memory reads and writes against ring indices and MMIO.
     */
    static void Barrier() noexcept {
        asm volatile("dmb sy" ::: "memory");
    }

    /**
     * @brief Publishes a queue structure's physical address.
     * @param offset Low-address MMIO register offset.
     * @param pointer Identity-mapped DMA structure.
     */
    void SetAddress(uintptr_t offset, const volatile void* pointer) const noexcept {
        const uintptr_t address    = reinterpret_cast<uintptr_t>(pointer);
        Mmio32(base_ + offset)     = static_cast<uint32_t>(address);
        Mmio32(base_ + offset + 4) = static_cast<uint32_t>(address >> 32);
    }

    /**
     * @brief Makes one descriptor available to the device.
     * @param index Descriptor ID.
     */
    void Ring(unsigned index) noexcept {
        const uint16_t next           = available_[1];
        available_[2 + next % kSlots] = static_cast<uint16_t>(index);
        Barrier();
        available_[1] = next + 1;
    }

    /**
     * @brief Snapshots the used index before reading device-written completions.
     * @return Total completed descriptor count, modulo 65536.
     */
    uint16_t Published() const noexcept {
        const auto index = static_cast<uint16_t>(used_[0] >> 16);
        Barrier();
        return index;
    }

    /**
     * @brief Queue transport base.
     */
    uintptr_t base_;
    /**
     * @brief Queue index written to the notification register.
     */
    unsigned number_;
    /**
     * @brief Last consumed device completion.
     */
    uint16_t consumed_;
    /**
     * @brief TX buffers still owned by the device.
     */
    bool in_flight_[kSlots];

    /**
     * @brief Driver descriptor table.
     */
    alignas(16) Descriptor descriptors_[kSlots];
    /**
     * @brief Driver-published ring.
     */
    alignas(2) volatile uint16_t available_[2 + kSlots];
    /**
     * @brief Device-published ring.
     */
    alignas(4) volatile uint32_t used_[1 + 2 * kSlots];
    /**
     * @brief Frame storage.
     */
    alignas(16) volatile uint8_t buffers_[kSlots][kBufferSize];
};

// NIC identity and its independently owned RX and TX queues.
constinit uintptr_t   g_nic = 0;
constinit unsigned    g_irq = 0;
constinit uint8_t     g_address[6]{};
constinit PacketQueue g_rx{};
constinit PacketQueue g_tx{};

/**
 * @brief Negotiates a modern network device and enables both packet queues.
 * @param base Device MMIO base.
 * @param interrupt Dedicated GIC IRQ.
 * @return True when the card is ready for frames.
 */
bool Start(uintptr_t base, unsigned interrupt) noexcept {
    Mmio32(base + 0x70) = 0;
    Mmio32(base + 0x70) = 3;
    Mmio32(base + 0x14) = 0;
    const uint32_t mac  = 1u << 5;
    if ((Mmio32(base + 0x10) & mac) == 0) {
        return false;
    }
    Mmio32(base + 0x14) = 1;
    if ((Mmio32(base + 0x10) & 1) == 0) {
        return false;
    }
    Mmio32(base + 0x24) = 0;
    Mmio32(base + 0x20) = mac;
    Mmio32(base + 0x24) = 1;
    Mmio32(base + 0x20) = 1;
    Mmio32(base + 0x70) = 11;
    if ((Mmio32(base + 0x70) & 8) == 0 || !g_rx.Initialize(base, 0) || !g_tx.Initialize(base, 1)) {
        return false;
    }

    for (unsigned index = 0; index < sizeof(g_address); ++index) {
        g_address[index] = *reinterpret_cast<volatile uint8_t*>(base + 0x100 + index);
    }
    g_nic = base;
    g_irq = interrupt;
    EnableVirtInterrupt(interrupt);
    Mmio32(base + 0x70) = 15;
    g_rx.Notify();
    return true;
}

}  // namespace

/**
 * @brief Probes modern MMIO transports and claims the first compatible network device.
 */
void InitializeEthernet() noexcept {
    for (unsigned slot = 0; slot < kSlotCount; ++slot) {
        const uintptr_t base = kTransport + 0x200 * slot;
        if (Mmio32(base) == 0x74726976 && Mmio32(base + 4) == 2 && Mmio32(base + 8) == 1) {
            if (!Start(base, kFirstIrq + slot)) {
                Mmio32(base + 0x70) = 0x80;
            }
            return;
        }
    }
}

/**
 * @brief Returns the ready network interface address, or null.
 */
const uint8_t* GetEthernetAddress() noexcept {
    return g_nic != 0 ? g_address : nullptr;
}

/**
 * @brief Clears NIC interrupt flags before the GIC IRQ is completed.
 * @param interrupt Current GIC ID.
 */
void AcknowledgeEthernet(unsigned interrupt) noexcept {
    if (g_nic != 0 && interrupt == g_irq) {
        Mmio32(g_nic + 0x64) = Mmio32(g_nic + 0x60);
    }
}

/**
 * @brief Receives completed frames in the current foreground context.
 * @param receive Consumer invoked for each complete Ethernet frame.
 */
void ReceiveEthernet(void (*receive)(const uint8_t*, size_t) noexcept) noexcept {
    if (g_nic != 0) {
        g_rx.Receive(receive);
    }
}

/**
 * @brief Queues a raw Ethernet frame.
 * @param bytes Borrowed frame contents.
 * @param length Length of the frame in bytes.
 * @return True when a TX descriptor was available.
 */
bool TransmitEthernet(const uint8_t* bytes, size_t length) noexcept {
    return g_nic != 0 && length <= kFrameLimit && g_tx.Send(bytes, length);
}

}  // namespace XOS::MiniOS::Detail
