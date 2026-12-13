/**
 * @file dma.h
 * @brief Single-page coherent buffers on direct-addressed DMA platforms.
 */

#ifndef MINIOS_DRIVERS_DMA_H
#define MINIOS_DRIVERS_DMA_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Returns a zeroed coherent frame fitting the device mask, or zero on failure.
 */
[[nodiscard]] uintptr_t ClaimDmaFrame(uint64_t mask = UINT64_MAX) noexcept;

/**
 * @brief Returns the buffer after its device has stopped accessing the page.
 */
void ReleaseDmaFrame(uintptr_t frame) noexcept;

/**
 * @brief Whether this board implements direct coherent DMA at the requested address width.
 */
[[nodiscard]] bool SupportsDmaMask(uint64_t mask) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
