/**
 * @file metal-context.h
 * @brief Initialize native Metal queues independently of render targets.
 */

#ifndef XOS_PICASSO_XPU_PLATFORM_METAL_CONTEXT_H
#define XOS_PICASSO_XPU_PLATFORM_METAL_CONTEXT_H

#include "../backend/host-context.h"

#import <Metal/Metal.h>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Keep the Metal device and graphics queue alive together.
 */
struct MetalContext {
    /**
     * @brief Adopt a validated host pair or open a private graphics queue.
     * @param host Native handles or an empty selection for discovery.
     * @throws std::invalid_argument If native handles disagree.
     * @throws std::runtime_error If no compatible queue is available.
     */
    explicit MetalContext(const HostContext& host);

    /**
     * @brief ARC retains the device that creates all resources for this surface.
     */
    id<MTLDevice> gpu_ = nil;

    /**
     * @brief Submission queue retained for the lifetime of the device wrapper.
     */
    id<MTLCommandQueue> queue_ = nil;
};

}

#endif
