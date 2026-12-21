/**
 * @file image-input.h
 * @brief Describe a native fullscreen input and restore its previous resource state.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_IMAGE_INPUT_H
#define NXR_RENDER_ADAPTER_D3D12_IMAGE_INPUT_H

#include "graphics.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Borrow an image already kept alive by the recording slot.
 */
struct ImageInput {
    /**
     * @brief Native image supporting a pixel shader resource view.
     */
    ID3D12Resource* resource_;

    /**
     * @brief Restore this state after sampling. Cached authored images are already readable.
     */
    D3D12_RESOURCE_STATES state_{D3D12_RESOURCE_STATE_COMMON};

    /**
     * @brief Explicit view format for typeless depth, or UNKNOWN for an inferred color view.
     */
    DXGI_FORMAT format_{DXGI_FORMAT_UNKNOWN};
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
