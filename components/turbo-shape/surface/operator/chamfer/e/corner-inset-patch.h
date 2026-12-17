/**
 * @file corner-inset-patch.h
 * @brief Corner inset patch used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_CORNER_INSET_PATCH_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_CORNER_INSET_PATCH_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Corner inset patch for chamfer editing.
 */
struct CornerInsetPatch {
    /**
     * @brief Layers.
     */
    InsetLayerStack layers_;

    /**
     * @brief Target position.
     */
    Point target_position_;
};
}

#endif
