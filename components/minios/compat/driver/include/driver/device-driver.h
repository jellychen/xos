/**
 * @file device-driver.h
 * @brief Compatibility driver identification shared with the platform core.
 */

#ifndef MINIOS_COMPAT_DRIVER_DEVICE_DRIVER_H
#define MINIOS_COMPAT_DRIVER_DEVICE_DRIVER_H

#include "device.h"

/**
 * @brief Static compatibility device driver identity.
 */
struct device_driver {
    /**
     * @brief Stable driver name for platform fallback matching.
     */
    const char* name;

    /**
     * @brief Optional compatible table ending in an empty record.
     */
    const struct of_device_id* of_match_table;

    /**
     * @brief Static drivers use no runtime module owner.
     */
    void* owner;
};

#endif
