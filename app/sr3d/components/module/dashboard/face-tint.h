/** @file face-tint.h
 * @brief Coplanar polygon highlight for mesh editing.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FACE_TINT_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FACE_TINT_H

#include "components/nerion/scene/material/basic.h"

namespace XOS::Sr3d::Detail {

/** @brief Keep the face selection translucent and behind any nearer geometry. */
inline Nerion::MeshBasicMaterial FaceTint(bool through) {
    Nerion::MeshBasicMaterial tint;
    tint.color_                 = {1, .64f, .04f, 1};
    tint.transparent_           = true;
    tint.opacity_               = .20f;
    tint.depth_write_override_  = false;
    tint.depth_test_            = !through;
    tint.polygon_offset_        = true;
    tint.polygon_offset_factor_ = -1;
    // Account for depth rounding on narrow bevel triangles at shallow view angles.
    tint.polygon_offset_units_  = -4;
    return tint;
}

}
#endif
