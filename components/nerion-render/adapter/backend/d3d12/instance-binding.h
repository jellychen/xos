/**
 * @file instance-binding.h
 * @brief GPU addresses and layout for one mesh instance command.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_INSTANCE_BINDING_H
#define NXR_RENDER_ADAPTER_D3D12_INSTANCE_BINDING_H

#include "graphics.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Borrow the instance and pose ranges protected by the active frame slot.
 */
struct InstanceBinding {
    /**
     * @brief Packed placements and optional Morph influences. A rigid batch has no pose address.
     */
    D3D12_GPU_VIRTUAL_ADDRESS placements_{};
    D3D12_GPU_VIRTUAL_ADDRESS morph_{};

    /**
     * @brief Active placement count and native bytes, including any shared basis.
     */
    std::size_t count_{};
    std::size_t bytes_{};

    /**
     * @brief Whether placement origins follow one common matrix basis.
     */
    bool compact_{};
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
