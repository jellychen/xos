/**
 * @file adapter.h
 * @brief Platform driver registration record.
 */

#ifndef MINIOS_COMPAT_DRIVER_ADAPTER_H
#define MINIOS_COMPAT_DRIVER_ADAPTER_H

#include "compat/driver/include/driver/platform-driver.h"
#include "drivers/driver.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Pairs a stable native descriptor with its compatibility callbacks.
 */
struct CompatAdapter : Driver {
    /**
     * @brief Borrowed until platform_driver_unregister returns.
     */
    platform_driver* implementation_;
};

}  // namespace XOS::MiniOS::Detail

#endif
