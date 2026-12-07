/**
 * @file virtio-block.cc
 * @brief Single-outstanding-request VirtIO block driver using interrupt completion.
 */

#include "drivers/virtio-block.h"

#include "arch/arm-common/virt-interrupt.h"
#include "arch/entry.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {
namespace {

// One eight-entry queue with three descriptors reused by the single synchronous request.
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

// Transport identity, device capacity and DMA state. All requests run on a single kernel CPU.
constinit uintptr_t g_base      = 0;
constinit unsigned  g_interrupt = 0;
constinit uint64_t  g_capacity  = 0;
alignas(16) constinit Descriptor g_descriptors[kEntries]{};
alignas(2) constinit volatile uint16_t g_avail[2 + kEntries]{};
alignas(4) constinit volatile uint32_t g_used[1 + kEntries * 2]{};
alignas(16) constinit uint64_t g_header[2]{};
constinit volatile uint8_t g_status = 255;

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
 * @brief Submits a synchronous block request and waits with interrupts enabled.
 * @param type Read, write or flush opcode.
 * @param sector Offset in sectors.
 * @param buffer Borrowed transfer buffer, unused for flush.
 * @param bytes Transfer size in bytes, zero for flush.
 * @return True when the device completed with status OK.
 */
bool Submit(uint32_t type, uint64_t sector, void* buffer, uint32_t bytes) noexcept {
    if (g_base == 0) {
        return false;
    }
    g_header[0]           = type;
    g_header[1]           = sector;
    g_status              = 255;
    const uint16_t status = bytes == 0 ? 1 : 2;
    g_descriptors[0]      = {reinterpret_cast<uintptr_t>(g_header), sizeof(g_header), 1, 1};
    if (bytes != 0) {
        g_descriptors[1] = {
            reinterpret_cast<uintptr_t>(buffer),
            bytes,
            static_cast<uint16_t>(type == kRead ? 3 : 1),
            status};
    }
    g_descriptors[status] = {reinterpret_cast<uintptr_t>(&g_status), 1, 2, 0};

    const uint16_t next          = g_avail[1];
    g_avail[2 + next % kEntries] = 0;
    asm volatile("dmb sy" ::: "memory");
    g_avail[1] = next + 1;
    asm volatile("dmb sy" ::: "memory");
    Mmio32(g_base + 0x50) = 0;
    while (static_cast<uint16_t>(g_used[0] >> 16) == next) {
        MiniOSWaitForInterrupt();
    }
    asm volatile("dmb sy" ::: "memory");
    return g_status == 0;
}

/**
 * @brief Negotiates the VERSION_1 and FLUSH features and initializes the request ring.
 * @param base Detected transport MMIO address.
 * @param interrupt GIC interrupt ID corresponding to the transport.
 * @return True when the block device can accept writable requests.
 */
bool Start(uintptr_t base, unsigned interrupt) noexcept {
    constexpr uint32_t flush    = 1 << 9;
    constexpr uint32_t readOnly = 1 << 5;
    Mmio32(base + 0x70)         = 0;
    Mmio32(base + 0x70)         = 3;
    Mmio32(base + 0x14)         = 0;
    if ((Mmio32(base + 0x10) & (flush | readOnly)) != flush) {
        return false;
    }
    Mmio32(base + 0x14) = 1;
    if ((Mmio32(base + 0x10) & 1) == 0) {
        return false;
    }
    Mmio32(base + 0x24) = 0;
    Mmio32(base + 0x20) = flush;
    Mmio32(base + 0x24) = 1;
    Mmio32(base + 0x20) = 1;
    Mmio32(base + 0x70) = 11;
    Mmio32(base + 0x30) = 0;
    if ((Mmio32(base + 0x70) & 8) == 0 || Mmio32(base + 0x34) < kEntries) {
        return false;
    }

    g_capacity = Mmio32(base + 0x100) | (static_cast<uint64_t>(Mmio32(base + 0x104)) << 32);
    if (g_capacity == 0) {
        return false;
    }
    Mmio32(base + 0x38) = kEntries;
    WriteAddress(base + 0x80, g_descriptors);
    WriteAddress(base + 0x90, g_avail);
    WriteAddress(base + 0xa0, g_used);
    asm volatile("dmb sy" ::: "memory");
    Mmio32(base + 0x44) = 1;
    g_base              = base;
    g_interrupt         = interrupt;
    EnableVirtInterrupt(interrupt);
    Mmio32(base + 0x70) = 15;
    return true;
}

}  // namespace

/**
 * @brief Starts the first compatible VirtIO block transport on Arm virt.
 */
void InitializeBlockDevice() noexcept {
    for (unsigned slot = 0; slot < 32; ++slot) {
        const uintptr_t base = 0x0a000000 + 0x200 * slot;
        if (Mmio32(base) == 0x74726976 && Mmio32(base + 4) == 2 && Mmio32(base + 8) == 2) {
            if (!Start(base, 48 + slot)) {
                Mmio32(base + 0x70) = 0x80;
            }
            return;
        }
    }
}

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

/**
 * @brief Deasserts the block device interrupt line.
 * @param interrupt Active controller interrupt ID.
 */
void AcknowledgeBlockDevice(unsigned interrupt) noexcept {
    if (g_base != 0 && interrupt == g_interrupt) {
        Mmio32(g_base + 0x64) = Mmio32(g_base + 0x60);
    }
}

}  // namespace XOS::MiniOS::Detail
