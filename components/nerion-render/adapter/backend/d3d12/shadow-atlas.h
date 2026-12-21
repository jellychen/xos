/**
 * @file shadow-atlas.h
 * @brief Own a reusable tiled D3D12 depth image for punctual and cascaded shadows.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADOW_ATLAS_H
#define NXR_RENDER_ADAPTER_D3D12_SHADOW_ATLAS_H

#include "../../shadow-atlas-cache.h"
#include "frame-slot.h"
#include "../../../core/pixel-size.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Persist the most recent atlas and its raster dependencies on this direct queue.
 */
struct ShadowAtlas {
    /**
     * @brief Track source geometry and light projections when all casters are rigid and opaque.
     */
    ShadowAtlasCache cache_;

    /**
     * @brief Extent, typeless depth resource and D32 view.
     */
    PixelSize                    size_{};
    ComPtr<ID3D12Resource>       image_;
    ComPtr<ID3D12DescriptorHeap> view_;

    /**
     * @brief Reuse the atlas at the same extent and retain it until the current frame retires.
     * @param device GPU used to allocate the atlas.
     * @param slot Frame slot that consumes the atlas.
     * @param size Physical dimensions requested by the light plan.
     */
    void Prepare(ID3D12Device* device, FrameSlot& slot, PixelSize size);
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
