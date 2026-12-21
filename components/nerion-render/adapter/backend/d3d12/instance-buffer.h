/**
 * @file instance-buffer.h
 * @brief Hold the published bytes of a reusable native placement stream.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_INSTANCE_BUFFER_H
#define NXR_RENDER_ADAPTER_D3D12_INSTANCE_BUFFER_H

#include "upload-page.h"

#include <memory>
#include <vector>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Keep CPU-readable bytes for diffing and a fence-leased upload buffer for drawing.
 */
struct InstanceBuffer {
    /**
     * @brief CPU mirror that the shared placement packer updates in place.
     */
    std::vector<std::byte> bytes_;

    /**
     * @brief Published stride in bytes, or zero while a revision is incomplete.
     */
    std::size_t stride_{};

    /**
     * @brief The encoder and all submitted lists reading the buffer own this allocation.
     */
    std::shared_ptr<UploadPage> page_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
