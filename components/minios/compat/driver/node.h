/**
 * @file node.h
 * @brief Private storage maintained for each enumerated platform device.
 */
#ifndef MINIOS_COMPAT_DRIVER_NODE_H
#define MINIOS_COMPAT_DRIVER_NODE_H

#include "compat/driver/include/driver/interrupt.h"
#include "compat/driver/include/driver/platform_device.h"
#include "drivers/device.h"

namespace XOS::MiniOS::Detail {

struct DmaBuffer;

/** @brief Stable bus node with one resettable probe arena and a cleanup stack. */
struct CompatNode : Device {
    /** @brief Board descriptor and current probe or binding. */
    platform_device* platform_ = nullptr;
    platform_driver* driver_   = nullptr;
    /** @brief Addressability and allocations owned only by this binding. */
    uint64_t dma_mask_ = UINT64_MAX;
    DmaBuffer* dma_ = nullptr;
    /** @brief Managed memory valid through the final cleanup action. */
    alignas(16) unsigned char arena_[512]{};
    size_t used_ = 0;
    /** @brief Nonblocking release callbacks, executed in reverse registration order. */
    void (*actions_[6])(void*){};
    void*    arguments_[6]{};
    unsigned count_ = 0;
    /** @brief Dedicated interrupt handler and its opaque argument. */
    irq_handler_t handler_ = nullptr;
    void*         cookie_  = nullptr;
};

}  // namespace XOS::MiniOS::Detail
#endif
