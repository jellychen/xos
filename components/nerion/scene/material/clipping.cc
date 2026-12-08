/**
 * @file clipping.cc
 * @brief Validate and publish a snapshot of a material's clipping equations.
 */

#include "clipping.h"

namespace XOS::Nerion {

void MaterialClipping::SetPlanes(std::span<const ClippingPlane> planes) {
    Detail::ValidateClippingPlanes(planes);
    // Validate and allocate before replacing the current list so existing views keep their state.
    if (planes.empty()) {
        planes_.reset();
        return;
    }
    planes_ = std::make_shared<const std::vector<ClippingPlane>>(planes.begin(), planes.end());
}

}  // namespace XOS::Nerion
