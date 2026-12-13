/**
 * @file driver-board.cc
 * @brief PL031 platform device on VersatilePB and Arm virt.
 */

#include "compat/driver/platform.h"
#include "compat/driver/include/driver/platform_device.h"
#include "arch/arm-common/virt-interrupt.h"

namespace XOS::MiniOS::Detail {

void InitializeCompatBoard() noexcept {
#if defined(MINIOS_ARM_VERSATILE)
    static constinit resource ranges[] = {DEFINE_RES_MEM(0x101e8000, 4096)};
#else
    static constinit resource ranges[] = {DEFINE_RES_MEM(0x09010000, 4096), DEFINE_RES_IRQ(34)};
#endif
    static constinit device_node     of{"arm,pl031"};
    static constinit platform_device rtc{
        .name          = "pl031",
        .id            = PLATFORM_DEVID_NONE,
        .dev           = {&of, nullptr, nullptr, nullptr, nullptr},
        .num_resources = sizeof(ranges) / sizeof(*ranges),
        .resource      = ranges
    };
    platform_device_register(&rtc);
}

bool RouteCompatInterrupt(unsigned irq, bool enable) noexcept {
#if !defined(MINIOS_ARM_VERSATILE)
    if (irq == 34) {
        if (enable) {
            EnableVirtInterrupt(irq);
        } else {
            DisableVirtSharedInterrupt(irq);
        }
        return true;
    }
#else
    (void)irq;
    (void)enable;
#endif
    return false;
}

}  // namespace XOS::MiniOS::Detail
