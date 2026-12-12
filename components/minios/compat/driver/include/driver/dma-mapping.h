/**
 * @file dma-mapping.h
 * @brief C driver interface for directly addressable coherent DMA buffers.
 */
#ifndef MINIOS_COMPAT_DRIVER_DMA_MAPPING_H
#define MINIOS_COMPAT_DRIVER_DMA_MAPPING_H
#include "slab.h"

#define DMA_BIT_MASK(bits) (UINT64_MAX >> (64 - (bits)))

/** @brief Selects the minimum address width supported by the board and device. */
MINIOS_DRIVER_API int dma_set_mask_and_coherent(struct device* dev, u64 mask);
/** @brief Allocates a single coherent buffer of at most one page. */
MINIOS_DRIVER_API void* dma_alloc_coherent(struct device* dev, size_t size, dma_addr_t* bus, gfp_t flags);
/** @brief Releases a matching buffer after device access has stopped. */
MINIOS_DRIVER_API void dma_free_coherent(struct device* dev, size_t size, void* data, dma_addr_t bus);
/** @brief Allocates a coherent buffer with automatic cleanup on probe rollback and detach. */
MINIOS_DRIVER_API void* dmam_alloc_coherent(struct device* dev, size_t size, dma_addr_t* bus, gfp_t flags);
#endif
