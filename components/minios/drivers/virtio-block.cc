/**
 * @file virtio-block.cc
 * @brief Single-outstanding-request VirtIO block driver using interrupt completion.
 */

#include "drivers/virtio-block.h"

#include "drivers/virtio-mmio.h"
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
constinit uintptr_t g_base     = 0;
constinit uint64_t  g_capacity = 0;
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
 * @brief Clears the published disk identity after DMA stops.
 * @param device Released transport.
 */
void ReleaseDisk(Device&) noexcept {
    g_base     = 0;
    g_capacity = 0;
    g_avail[1] = 0;
    g_used[0]  = 0;
}

/**
 * @brief Accepts the first writable disk with flush support.
 * @param device Enumerated block transport.
 * @return Whether the disk can serve the filesystem.
 */
ProbeResult ProbeDisk(Device& device) noexcept {
    constexpr uint32_t flush    = 1 << 9;
    constexpr uint32_t readOnly = 1 << 5;
    const uintptr_t    base     = device.Resource().base_;
    if (g_base || !device.Manage(ReleaseDisk) || !BeginVirtio(device, flush, readOnly)) {
        return ProbeResult::REJECT;
    }
    Mmio32(base + 0x30) = 0;
    if (Mmio32(base + 0x34) < kEntries) {
        return ProbeResult::REJECT;
    }

    g_capacity = Mmio32(base + 0x100) | (static_cast<uint64_t>(Mmio32(base + 0x104)) << 32);
    if (g_capacity == 0) {
        return ProbeResult::REJECT;
    }
    Mmio32(base + 0x38) = kEntries;
    WriteAddress(base + 0x80, g_descriptors);
    WriteAddress(base + 0x90, g_avail);
    WriteAddress(base + 0xa0, g_used);
    asm volatile("dmb sy" ::: "memory");
    Mmio32(base + 0x44) = 1;
    g_base              = base;
    StartVirtio(device);
    return ProbeResult::BOUND;
}

}  // namespace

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
