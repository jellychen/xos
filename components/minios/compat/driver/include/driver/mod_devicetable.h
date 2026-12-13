/**
 * @file mod_devicetable.h
 * @brief Board-compatible strings used for OF matching.
 */

#ifndef MINIOS_COMPAT_DRIVER_MOD_DEVICETABLE_H
#define MINIOS_COMPAT_DRIVER_MOD_DEVICETABLE_H

/**
 * @brief A terminated OF match entry with optional per-model settings.
 */
struct of_device_id {
    /**
     * @brief Device-tree compatible string, empty at the sentinel.
     */
    char compatible[128];

    /**
     * @brief Borrowed driver match data.
     */
    const void* data;
};

#endif
