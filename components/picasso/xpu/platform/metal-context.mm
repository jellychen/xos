/**
 * @file metal-context.mm
 * @brief Select or borrow a Metal graphics queue.
 */

#include "metal-context.h"

#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Adopt a validated host pair or open a private graphics queue.
 * @param host Native handles or an empty selection for discovery.
 * @throws std::invalid_argument If native handles disagree.
 * @throws std::runtime_error If no compatible queue is available.
 */
MetalContext::MetalContext(const HostContext& host) {
    /*
     * Strong ARC references retain borrowed objects without transferring ownership.
     */
    gpu_   = host.device_ ? (__bridge id<MTLDevice>)host.device_ : MTLCreateSystemDefaultDevice();
    queue_ = host.queue_ ? (__bridge id<MTLCommandQueue>)host.queue_ : [gpu_ newCommandQueue];
    if (queue_ && queue_.device != gpu_) {
        throw std::invalid_argument("Metal queue belongs to a different device");
    }
    if (!queue_) {
        throw std::runtime_error("Metal device unavailable");
    }
}

}
