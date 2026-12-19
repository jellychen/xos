/**
 * @file non-manifold.h
 * @brief Separates and trims pinched boundary corners.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_V_NON_MANIFOLD_H
#define TS_SURFACE_OPERATOR_CHAMFER_V_NON_MANIFOLD_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "surface/utilities.h"

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief Repairs vertices shared by otherwise independent open fans.
 */
class NonManifold final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Separates boundary fans before beveling their independent corners.
     * @param mesh Shared mesh handle passed by reference.
     * @param weight Positive fraction of the shortest incident edge.
     * @return False without publication if there is no pinch or the cuts do not fit.
     */
    static bool Exec(std::shared_ptr<Mesh>& mesh, float weight = 0.1f);
};

}

#endif
