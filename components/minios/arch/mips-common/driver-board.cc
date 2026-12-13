/**
 * @file driver-board.cc
 * @brief Malta FPGA switch register on the uncached CBUS window.
 */

#include "compat/driver/platform.h"
#include "compat/driver/include/driver/platform_device.h"

namespace XOS::MiniOS::Detail {

void InitializeCompatBoard() noexcept {
    static constinit resource        ranges[] = {DEFINE_RES_MEM(0xbf000010, 4)};
    static constinit device_node     of{"mti,malta-switch"};
    static constinit platform_device switches{
        .name          = "switches",
        .id            = PLATFORM_DEVID_NONE,
        .dev           = {&of, nullptr, nullptr, nullptr, nullptr},
        .num_resources = 1,
        .resource      = ranges
    };
    platform_device_register(&switches);
}

bool RouteCompatInterrupt(unsigned, bool) noexcept {
    return false;
}

}  // namespace XOS::MiniOS::Detail
