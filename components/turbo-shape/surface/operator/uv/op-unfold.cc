/**
 * @file op-unfold.cc
 * @brief Op unfold for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/parameterization.h"

namespace XOS::TS::Surface::UVOps {

/**
 * @brief Computes a planar parameterization of the selected faces.
 * @return True if the requested operation succeeds.
 */
bool OP::Unfold() {
    assert(mesh_);

    BreakThrough();

    if (!HasBoundary()) {
        return false;
    }

    /*
     * 3.LCMS.
     */
    LscmParameterization(*mesh_.get(), true);

    return true;
}

}
