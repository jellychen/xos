/**
 * @file op-laplace-smoothing-context.h
 * @brief Op laplace smoothing context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_OP_LAPLACE_SMOOTHING_CONTEXT_H
#define TS_SURFACE_OPERATOR_DEFORMATION_OP_LAPLACE_SMOOTHING_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"
#include "position-drag.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief operation laplace smoothing context for deformation editing.
 */
class OPLaplaceSmoothingContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation laplace
     * smoothing context.
     * @param mesh Shared mesh handle.
     */
    OPLaplaceSmoothingContext(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Records the source and target position of one vertex for an interactive edit.
     */
    struct V {
        /**
         * @brief Vertex associated with this record.
         */
        Vertex vertex_;

        /**
         * @brief Initial position or range boundary.
         */
        glm::vec3 start_ = {0, 0, 0};

        /**
         * @brief Target of the current operation.
         */
        glm::vec3 target_ = {0, 0, 0};
    };

    /**
     * @brief Reports the current relative displacement.
     * @return Percent offset.
     */
    float PercentOffset() const;

    /**
     * @brief Updates the displacement relative to the reference length.
     * @param offset Relative displacement as a fraction of the reference length.
     */
    void SetPercentOffset(float offset);

private:

    /**
     * @brief Non-owning position identity and layout captured at initialization.
     */
    Detail::PositionDrag drag_;

    /**
     * @brief Offset of the percent.
     */
    float percent_offset_ = 0;

    /**
     * @brief Start positions and displacement data captured during the last successful edit.
     */
    std::vector<V> vs_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
