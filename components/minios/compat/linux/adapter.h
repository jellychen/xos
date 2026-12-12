/**
 * @file adapter.h
 * @brief Platform driver registration record.
 */
#ifndef MINIOS_COMPAT_LINUX_ADAPTER_H
#define MINIOS_COMPAT_LINUX_ADAPTER_H

#include "compat/linux/include/linux/platform-driver.h"
#include "drivers/driver.h"

namespace XOS::MiniOS::Detail {

/** @brief Pairs a stable native descriptor with its Linux callbacks. */
struct LinuxAdapter : Driver {
    /** @brief Borrowed until platform_driver_unregister returns. */
    platform_driver* implementation_;
};

}  // namespace XOS::MiniOS::Detail
#endif
