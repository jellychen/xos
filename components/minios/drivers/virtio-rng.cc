/**
 * @file virtio-rng.cc
 * @brief Single-buffer VirtIO entropy queue with interrupt-driven completion.
 */

#include "drivers/virtio-rng.h"

#include "abi/syscall.h"
#include "arch/arm-common/virt-interrupt.h"
#include "arch/entry.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {
namespace {

// One reusable writable descriptor, published into an eight-entry split ring.
constexpr unsigned kQueueEntries = 8;
constexpr unsigned kEntropyBytes = 64;

/**
 * @brief VirtIO queue descriptor for a device-writable entropy buffer.
 */
struct EntropyDescriptor {
    /**
     * @brief Guest physical address of the buffer.
     */
    uint64_t address_;
    /**
     * @brief Maximum number of bytes available to the device.
     */
    uint32_t length_;
    /**
     * @brief Descriptor flags. Bit 1 allows the device to write.
     */
    uint16_t flags_;
    /**
     * @brief Unused descriptor link.
     */
    uint16_t next_;
};

static_assert(sizeof(EntropyDescriptor) == 16);

// Only one kernel CPU accesses the queue. The device owns the buffer while a request is live.
constinit uintptr_t g_port      = 0;
constinit unsigned  g_interrupt = 0;
constinit bool      g_failed    = false;
constinit unsigned  g_cursor    = 0;
constinit unsigned  g_end       = 0;
alignas(16) constinit EntropyDescriptor g_descriptors[kQueueEntries]{};
alignas(2) constinit volatile uint16_t g_available[2 + kQueueEntries]{};
alignas(4) constinit volatile uint32_t g_used[1 + 2 * kQueueEntries]{};
alignas(16) constinit volatile uint8_t g_bytes[kEntropyBytes]{};

/**
 * @brief Publishes an identity-mapped memory address to the device.
 * @param offset Low address register offset.
 * @param pointer Kernel object address.
 */
void PublishAddress(unsigned offset, const volatile void* pointer) noexcept {
    const uintptr_t address     = reinterpret_cast<uintptr_t>(pointer);
    Mmio32(g_port + offset)     = static_cast<uint32_t>(address);
    Mmio32(g_port + offset + 4) = static_cast<uint32_t>(address >> 32);
}

/**
 * @brief Releases the now-empty buffer to the entropy device.
 */
void Request() noexcept {
    g_cursor                               = 0;
    g_end                                  = 0;
    const uint16_t index                   = g_available[1];
    g_available[2 + index % kQueueEntries] = 0;
    asm volatile("dmb sy" ::: "memory");
    g_available[1] = index + 1;
    asm volatile("dmb sy" ::: "memory");
    Mmio32(g_port + 0x50) = 0;
}

/**
 * @brief Checks whether the outstanding request has completed with usable bytes.
 * @return True if data is available.
 */
bool Reap() noexcept {
    const uint16_t completed = static_cast<uint16_t>(g_used[0] >> 16);
    if (completed != g_available[1]) {
        return false;
    }
    asm volatile("dmb sy" ::: "memory");
    const unsigned slot  = static_cast<uint16_t>(completed - 1) % kQueueEntries;
    const uint32_t bytes = g_used[2 + slot * 2];
    if (g_used[1 + slot * 2] != 0 || bytes == 0 || bytes > kEntropyBytes) {
        g_failed              = true;
        Mmio32(g_port + 0x70) = 0x8f;
        return false;
    }
    g_end = bytes;
    return true;
}

/**
 * @brief Negotiates a modern entropy device and installs its single queue.
 * @param port VirtIO MMIO base.
 * @param interrupt GIC interrupt ID.
 * @return True when the driver is ready to request data.
 */
bool Start(uintptr_t port, unsigned interrupt) noexcept {
    Mmio32(port + 0x70) = 0;
    Mmio32(port + 0x70) = 3;
    Mmio32(port + 0x14) = 1;
    if ((Mmio32(port + 0x10) & 1) == 0) {
        return false;
    }

    Mmio32(port + 0x24) = 0;
    Mmio32(port + 0x20) = 0;
    Mmio32(port + 0x24) = 1;
    Mmio32(port + 0x20) = 1;
    Mmio32(port + 0x70) = 11;
    Mmio32(port + 0x30) = 0;
    if ((Mmio32(port + 0x70) & 8) == 0 || Mmio32(port + 0x34) < kQueueEntries) {
        return false;
    }

    g_port              = port;
    g_interrupt         = interrupt;
    g_descriptors[0]    = {reinterpret_cast<uintptr_t>(g_bytes), kEntropyBytes, 2, 0};
    Mmio32(port + 0x38) = kQueueEntries;
    PublishAddress(0x80, g_descriptors);
    PublishAddress(0x90, g_available);
    PublishAddress(0xa0, g_used);
    asm volatile("dmb sy" ::: "memory");
    Mmio32(port + 0x44) = 1;
    EnableVirtInterrupt(interrupt);
    Mmio32(port + 0x70) = 15;
    Request();
    return true;
}

}  // namespace

/**
 * @brief Claims the first compatible entropy device on the QEMU virt transports.
 */
void InitializeEntropy() noexcept {
    for (unsigned slot = 0; slot < 32; ++slot) {
        const uintptr_t port = 0x0a000000 + 0x200 * slot;
        if (Mmio32(port) != 0x74726976 || Mmio32(port + 4) != 2 || Mmio32(port + 8) != 4) {
            continue;
        }
        if (!Start(port, 48 + slot)) {
            Mmio32(port + 0x70) = 0x80;
        }
        return;
    }
}

/**
 * @brief Copies fresh bytes from the device buffer, clearing each consumed byte.
 * @param output Writable kernel destination.
 * @param length Requested byte count.
 * @param wait Whether to block when the outstanding request is incomplete.
 * @return Number read or a negative error from the device or wait policy.
 */
int ReadEntropy(uint8_t* output, size_t length, bool wait) noexcept {
    using namespace Abi;

    if (length > 256) {
        return -kInvalid;
    }
    if (length == 0) {
        return 0;
    }
    if (g_port == 0) {
        return -kNotImplemented;
    }

    size_t copied = 0;
    while (copied < length) {
        if (g_failed) {
            return copied == 0 ? -kIo : static_cast<int>(copied);
        }
        if (g_cursor == g_end && !Reap()) {
            if (g_failed) {
                continue;
            }
            if (!wait) {
                return copied == 0 ? -kAgain : static_cast<int>(copied);
            }
            MiniOSWaitForInterrupt();
            continue;
        }

        // Refill only after all bytes in this device completion have been consumed.
        while (g_cursor < g_end && copied < length) {
            output[copied++]    = g_bytes[g_cursor];
            g_bytes[g_cursor++] = 0;
        }
        if (g_cursor == g_end) {
            Request();
        }
    }
    return static_cast<int>(copied);
}

/**
 * @brief Acknowledges a pending entropy queue notification.
 * @param interrupt Active GIC ID.
 */
void AcknowledgeEntropy(unsigned interrupt) noexcept {
    if (g_port != 0 && interrupt == g_interrupt) {
        Mmio32(g_port + 0x64) = Mmio32(g_port + 0x60);
    }
}

}  // namespace XOS::MiniOS::Detail
