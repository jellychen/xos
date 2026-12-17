/**
 * @file non-manifold.h
 * @brief Non manifold for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_V_NON_MANIFOLD_H
#define TS_SURFACE_OPERATOR_CHAMFER_V_NON_MANIFOLD_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "surface/utilities.h"

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief Non manifold for chamfer editing.
 */
class NonManifold final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Evaluates the prepared topology using the supplied positions.
     * @param mesh Shared mesh handle passed by reference.
     * @param weight Weight.
     * @return True if the requested operation succeeds.
     */
    static bool Exec(std::shared_ptr<Mesh>& mesh, float weight = 0.1f);
};

}

#endif
