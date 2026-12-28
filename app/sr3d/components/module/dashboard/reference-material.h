/**
 * @file reference-material.h
 * @brief Display non-printing image planes independently of document illumination.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_REFERENCE_MATERIAL_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_REFERENCE_MATERIAL_H

#include "components/nerion/scene/material/basic.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the authored sRGB texture in object, matcap and rendered views.
 * @param image Immutable pixels shared with the document and its history.
 * @return Unlit, two-sided surface preserving PNG transparency.
 */
[[nodiscard]] inline Nerion::MeshBasicMaterial ReferenceMaterial(
    const std::shared_ptr<const Nerion::Texture>& image) {
    Nerion::MeshBasicMaterial guide;
    guide.map_                 = image;
    guide.allow_override_      = false;
    guide.fog_                 = false;
    guide.transparent_         = true;
    guide.unlit_.double_sided_ = true;
    guide.force_single_pass_   = true;
    return guide;
}
}
#endif
