/**
 * @file bevel-session.h
 * @brief Bevel session for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_BEVEL_SESSION_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_BEVEL_SESSION_H

#include "op.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Bevel session for chamfer editing.
 */
class BevelSession final {
public:

    /**
     * @brief Executes the requested operation.
     * @param mesh Surface mesh borrowed for the operation.
     * @param selectedEdges Edges selected for the edit.
     * @param options Settings for this operation.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh>
    Run(const Mesh* mesh, std::span<const Edge> selectedEdges, const BevelOptions* options) const;
};

}

#endif
