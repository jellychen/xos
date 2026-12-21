/**
 * @file device.h
 * @brief Compatibility driver data and managed cleanup interface.
 */

#ifndef MINIOS_COMPAT_DRIVER_DEVICE_H
#define MINIOS_COMPAT_DRIVER_DEVICE_H

#include "types.h"
#include "err.h"
#include "of.h"

/**
 * @brief Platform device metadata borrowed until device release.
 */
struct device {
    /**
     * @brief Optional board description and configuration.
     */
    struct device_node* of_node;

    /**
     * @brief Optional board-specific data borrowed by the driver.
     */
    void* platform_data;

    /**
     * @brief Driver-private data reset on detach.
     */
    void* driver_data;

    /**
     * @brief Opaque MiniOS binding and selected OF entry.
     */
    void* minios_node;

    /**
     * @brief Matched device identifier retained for the current binding.
     */
    const struct of_device_id* minios_match;
};

#define dev_get_platdata(dev) ((dev)->platform_data)
#define dev_get_drvdata(dev) ((dev)->driver_data)
#define dev_set_drvdata(dev, value) ((dev)->driver_data = (value))
#define device_get_match_data(dev) ((dev)->minios_match ? (dev)->minios_match->data : NULL)
#define of_device_get_match_data(dev) device_get_match_data(dev)

/**
 * @brief Registers cleanup or immediately executes it if registration fails.
 * @param dev Probing device.
 * @param action Nonblocking cleanup function.
 * @param data Opaque callback argument.
 * @return Zero or negative errno.
 */
MINIOS_DRIVER_API int
devm_add_action_or_reset(struct device* dev, void (*action)(void*), void* data);

MINIOS_DRIVER_API int devm_add_action(struct device* dev, void (*action)(void*), void* data);

#endif
