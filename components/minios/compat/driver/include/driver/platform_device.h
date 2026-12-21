/**
 * @file platform_device.h
 * @brief Compatibility platform enumeration, binding and resource lookup.
 */

#ifndef MINIOS_COMPAT_DRIVER_PLATFORM_DEVICE_H
#define MINIOS_COMPAT_DRIVER_PLATFORM_DEVICE_H

#include "platform-driver.h"
#include "ioport.h"

#define PLATFORM_DEVID_NONE (-1)

/**
 * @brief Board-owned device and resource array kept alive through unregister.
 */
struct platform_device {
    /**
     * @brief Hardware name and instance number.
     */
    const char* name;

    /**
     * @brief Platform instance identifier distinguishing devices of one kind.
     */
    int id;

    /**
     * @brief Embedded compatibility device.
     */
    struct device dev;

    /**
     * @brief Borrowed resource list and entry count.
     */
    unsigned num_resources;

    /**
     * @brief Resource array borrowed for the lifetime of registration.
     */
    struct resource* resource;
};

#define platform_get_drvdata(pdev) dev_get_drvdata(&(pdev)->dev)
#define platform_set_drvdata(pdev, value) dev_set_drvdata(&(pdev)->dev, value)

MINIOS_DRIVER_API int  platform_driver_register(struct platform_driver* driver);
MINIOS_DRIVER_API void platform_driver_unregister(struct platform_driver* driver);
MINIOS_DRIVER_API int  platform_device_register(struct platform_device* pdev);
MINIOS_DRIVER_API void platform_device_unregister(struct platform_device* pdev);
MINIOS_DRIVER_API struct resource*
platform_get_resource(struct platform_device* pdev, unsigned type, unsigned index);
MINIOS_DRIVER_API int           platform_get_irq(struct platform_device* pdev, unsigned index);
MINIOS_DRIVER_API void __iomem* devm_platform_ioremap_resource(
    struct platform_device* pdev,
    unsigned                index);

MINIOS_DRIVER_API struct resource*
platform_get_resource_byname(struct platform_device* pdev, unsigned type, const char* name);
MINIOS_DRIVER_API int platform_get_irq_byname(struct platform_device* pdev, const char* name);
MINIOS_DRIVER_API int platform_irq_count(struct platform_device* pdev);
MINIOS_DRIVER_API void __iomem* devm_platform_get_and_ioremap_resource(
    struct platform_device* pdev,
    unsigned                index,
    struct resource**       result);
MINIOS_DRIVER_API void __iomem* devm_platform_ioremap_resource_byname(
    struct platform_device* pdev,
    const char*             name);

#define platform_get_irq_optional platform_get_irq
#define platform_get_irq_byname_optional platform_get_irq_byname

#if defined(__APPLE__)
#define MINIOS_DRIVER_SECTION "__DATA,__minios_drv"
#else
#define MINIOS_DRIVER_SECTION ".minios.drivers"
#endif

#define module_platform_driver(drv)                          \
    static struct platform_driver* const minios_driver_##drv \
        __attribute__((used, section(MINIOS_DRIVER_SECTION), aligned(sizeof(void*)))) = &(drv)

#endif
