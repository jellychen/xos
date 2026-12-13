/**
 * @file platform-driver.h
 * @brief Version 6.1 and Android common platform callback surface.
 */

#ifndef MINIOS_COMPAT_DRIVER_PLATFORM_DRIVER_H
#define MINIOS_COMPAT_DRIVER_PLATFORM_DRIVER_H

#include "device-driver.h"

struct platform_device;

/**
 * @brief Static platform implementation registered with the MiniOS driver bus.
 */
struct platform_driver {
    /**
     * @brief Returns zero or a negative compatibility error, including -EPROBE_DEFER.
     */
    int (*probe)(struct platform_device*);

    /**
     * @brief Version 6.1 removal callback.
     */
    int (*remove)(struct platform_device*);

    /**
     * @brief Optional void-returning removal callback for transitional kernels.
     */
    void (*remove_new)(struct platform_device*);

    /**
     * @brief Name and OF matching metadata.
     */
    struct device_driver driver;
};

#endif
