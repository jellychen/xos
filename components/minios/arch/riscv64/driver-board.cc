/**
 * @file driver-board.cc
 * @brief Goldfish RTC register window on the virt system bus.
 */

#include "arch/riscv64/virt.h"
#include "compat/driver/platform.h"
#include "compat/driver/include/driver/platform_device.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Publishes the read-only RTC counter to the portable register driver.
 */
void InitializeCompatBoard() noexcept {
    static constinit resource        ranges[] = {DEFINE_RES_MEM(Virt::kRtc, 8)};
    static constinit device_node     of{"google,goldfish-rtc"};
    static constinit platform_device rtc{
        .name          = "goldfish-rtc",
        .id            = PLATFORM_DEVID_NONE,
        .dev           = {&of, nullptr, nullptr, nullptr, nullptr},
        .num_resources = 1,
        .resource      = ranges
    };
    platform_device_register(&rtc);
}

/**
 * @brief The compatibility register window has no interrupt resource.
 * @return False for every unassigned interrupt.
 */
bool RouteCompatInterrupt(unsigned, bool) noexcept {
    return false;
}

}  // namespace XOS::MiniOS::Detail
