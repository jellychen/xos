/**
 * @file virtio-mmio.cc
 * @brief Common feature negotiation, reset ordering and IRQ acknowledgement.
 */

#include "drivers/virtio-mmio.h"

#include "arch/arm-common/virt-interrupt.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Stops DMA before earlier managed actions can recycle the queue storage.
 * @param device Transport still mapped by the bus.
 */
void ResetTransport(Device& device) noexcept {
    const auto& resource = device.Resource();
    DisableVirtSharedInterrupt(resource.irq_);
    Mmio32(resource.base_ + 0x70) = 0;
    while (Mmio32(resource.base_ + 0x70) != 0) {
        asm volatile("yield");
    }
    asm volatile("dsb sy" ::: "memory");
}

}  // namespace

/**
 * @brief Starts a clean negotiation, including mandatory modern transport support.
 * @param device Mapped transport.
 * @param required Device features that the driver uses.
 * @param forbidden Features requiring unsupported semantics.
 * @param optional Optional low feature bits, replaced with the accepted subset.
 * @return True if the requested features were accepted.
 */
bool BeginVirtio(
    Device&   device,
    uint32_t  required,
    uint32_t  forbidden,
    uint32_t* optional) noexcept {
    const uintptr_t base = device.Resource().base_;
    if (device.Resource().size_ < 0x200 || !device.Manage(ResetTransport)) {
        return false;
    }
    ResetTransport(device);
    Mmio32(base + 0x70)     = 1;
    Mmio32(base + 0x70)     = 3;
    Mmio32(base + 0x14)     = 0;
    const uint32_t features = Mmio32(base + 0x10);
    Mmio32(base + 0x14)     = 1;
    if ((features & required) != required || (features & forbidden) || !(Mmio32(base + 0x10) & 1)) {
        return false;
    }
    if (optional) {
        *optional &= features;
        required |= *optional;
    }
    Mmio32(base + 0x24) = 0;
    Mmio32(base + 0x20) = required;
    Mmio32(base + 0x24) = 1;
    Mmio32(base + 0x20) = 1;
    Mmio32(base + 0x70) = 11;
    return (Mmio32(base + 0x70) & 8) != 0;
}

/**
 * @brief Orders ring publication before DRIVER_OK and interrupt delivery.
 * @param device Fully configured device.
 */
void StartVirtio(Device& device) noexcept {
    asm volatile("dmb sy" ::: "memory");
    Mmio32(device.Resource().base_ + 0x70) = 15;
    EnableVirtInterrupt(device.Resource().irq_);
}

/**
 * @brief Handles both queue and configuration notifications.
 * @param device IRQ owner.
 */
void AcknowledgeVirtio(Device& device) noexcept {
    const uintptr_t base = device.Resource().base_;
    Mmio32(base + 0x64)  = Mmio32(base + 0x60);
}

}  // namespace XOS::MiniOS::Detail
