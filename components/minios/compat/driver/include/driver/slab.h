/**
 * @file slab.h
 * @brief Bounded per-device memory reclaimed automatically on detach.
 */

#ifndef MINIOS_COMPAT_DRIVER_SLAB_H
#define MINIOS_COMPAT_DRIVER_SLAB_H

#include "device.h"
#define GFP_KERNEL 0
MINIOS_DRIVER_API void* devm_kzalloc(struct device* dev, size_t size, gfp_t flags);
MINIOS_DRIVER_API void* devm_kcalloc(struct device* dev, size_t count, size_t size, gfp_t flags);

MINIOS_DRIVER_API void* devm_kmalloc(struct device* dev, size_t size, gfp_t flags);
MINIOS_DRIVER_API void*
devm_kmalloc_array(struct device* dev, size_t count, size_t size, gfp_t flags);
MINIOS_DRIVER_API void*
devm_kmemdup(struct device* dev, const void* source, size_t size, gfp_t flags);

#endif
