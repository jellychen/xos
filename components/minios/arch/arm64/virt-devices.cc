/**
 * @file virt-devices.cc
 * @brief Single-pass enumeration of the Arm virt board's fixed transport window.
 */

#include "arch/arm64/virt-devices.h"

#include "arch/platform.h"
#include "arch/arm64/clock.h"
#include "kernel/alarm.h"
#include "drivers/mmio.h"
#include "drivers/virtio-block.h"
#include "drivers/virtio-input.h"
#include "drivers/virtio-net.h"
#include "drivers/virtio-rng.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Board MMIO base, bytes per slot, total slots and first GIC SPI ID.
 */
constexpr uintptr_t kBase     = 0x0a000000;
constexpr unsigned  kStride   = 0x200;
constexpr unsigned  kSlots    = 32;
constexpr unsigned  kFirstIrq = 48;

/**
 * @brief Permanent slot addresses double as the interrupt dispatch table.
 */
constinit DriverBus g_virt{};
constinit Device    g_slots[kSlots]{};

}  // namespace

/**
 * @brief Matches each populated modern transport once, leaving unknown IDs visible.
 */
void InitializeVirtDevices() noexcept {
#if MINIOS_MODULE_network
    if (!g_virt.Register(kVirtioNet)) {
        HaltCpu();
    }
#endif
    if (!g_virt.Register(kVirtioBlock)) {
        HaltCpu();
    }
#if MINIOS_MODULE_entropy
    if (!g_virt.Register(kVirtioRng)) {
        HaltCpu();
    }
#endif
#if MINIOS_MODULE_desktop
    if (!g_virt.Register(kVirtioInput)) {
        HaltCpu();
    }
#endif
    for (unsigned slot = 0; slot < kSlots; ++slot) {
        const uintptr_t base = kBase + kStride * slot;
        if (Mmio32(base) != 0x74726976 || Mmio32(base + 4) != 2) {
            continue;
        }

        const uint32_t id = Mmio32(base + 8);
        if (id && !g_virt.Add(g_slots[slot], {id, kFirstIrq + slot, base, kStride})) {
            HaltCpu();
        }
    }
}

bool SuspendVirtDevices(unsigned milliseconds) noexcept {
    if (g_virt.Suspended()) {
        return g_virt.Resume();
    }
    if (!g_virt.Suspend()) {
        return false;
    }

    /*
     * A managed transport reset must complete before the driver releases DMA storage.
     */
    const uint64_t start = CounterNow();
    SleepKernel(milliseconds);
    ResumeClock(start);
    if (g_virt.Resume()) {
        return true;
    }

    /*
     * The bus rolled back the partial probe. Retry once with all DMA pages available.
     */
    return g_virt.Resume();
}

/**
 * @brief Exposes the inventory without allowing runtime detach of mounted devices.
 * @return Boot bus.
 */
const DriverBus& VirtDevices() noexcept {
    return g_virt;
}

/**
 * @brief Maps the GIC number directly to a live binding.
 * @param interrupt Interrupt ID.
 * @return Bound device, or null outside the populated range.
 */
Device* VirtInterruptDevice(unsigned interrupt) noexcept {
    const unsigned slot = interrupt - kFirstIrq;
    return slot < kSlots && g_slots[slot].Owner() ? &g_slots[slot] : nullptr;
}

}  // namespace XOS::MiniOS::Detail
