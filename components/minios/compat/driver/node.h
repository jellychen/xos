/**
 * @file node.h
 * @brief Private storage maintained for each enumerated platform device.
 */

#ifndef MINIOS_COMPAT_DRIVER_NODE_H
#define MINIOS_COMPAT_DRIVER_NODE_H

#include "compat/driver/include/driver/interrupt.h"
#include "compat/driver/include/driver/channel.h"
#include "drivers/device.h"

namespace XOS::MiniOS::Detail {

struct DmaBuffer;

/**
 * @brief Stable bus node with one resettable probe arena and a cleanup stack.
 */
struct CompatNode : Device {
    /**
     * @brief Command endpoint only visible while the binding is published.
     */
    minios_command_fn command_ = nullptr;

    /**
     * @brief Prevents recursive calls and removal from an active request.
     */
    bool calling_ = false;

    /**
     * @brief Board descriptor and current probe or binding.
     */
    platform_device* platform_ = nullptr;

    /**
     * @brief Driver being probed or bound, null while detached.
     */
    platform_driver* driver_ = nullptr;

    /**
     * @brief Addressability and allocations owned only by this binding.
     */
    uint64_t dma_mask_ = UINT64_MAX;

    /**
     * @brief Head of the DMA allocation list for this binding.
     */
    DmaBuffer* dma_ = nullptr;

    /**
     * @brief Managed memory valid through the final cleanup action.
     */
    alignas(16) unsigned char arena_[512]{};

    /**
     * @brief Bytes consumed in the probe arena including alignment.
     */
    size_t used_ = 0;

    /**
     * @brief Nonblocking release callbacks, executed in reverse registration order.
     */
    void (*actions_[6])(void*){};

    /**
     * @brief Callback arguments indexed in parallel with cleanup actions.
     */
    void* arguments_[6]{};

    /**
     * @brief Number of registered cleanup actions still pending.
     */
    unsigned count_ = 0;

    /**
     * @brief Dedicated interrupt handler and its opaque argument.
     */
    irq_handler_t handler_ = nullptr;

    /**
     * @brief Opaque argument passed to the interrupt handler.
     */
    void* cookie_ = nullptr;
};

}  // namespace XOS::MiniOS::Detail

#endif
