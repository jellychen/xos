/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_PARAMETERIZATION_OP_H
#define TS_SURFACE_OPERATOR_PARAMETERIZATION_OP_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/math/vector.h"
#include "surface/mesh.h"
#include "surface/utilities.h"

namespace XOS::TS::Surface::ParameterizationOps {

/**
 * @brief Applies parameterization editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this parameterization
     * editing operation.
     * @param mesh Shared mesh handle passed by reference.
     */
    OP(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Retrieves the spherical of the parameterization editing operation.
     * @return True if the requested operation succeeds.
     */
    bool Spherical();

    /**
     * @brief Retrieves the cylindrical of the parameterization editing operation.
     * @return True if the requested operation succeeds.
     */
    bool Cylindrical();

    /**
     * @brief Retrieves the triplanar of the parameterization editing operation.
     * @return True if the requested operation succeeds.
     */
    bool Triplanar();

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh>& mesh_;
};

}

#endif
