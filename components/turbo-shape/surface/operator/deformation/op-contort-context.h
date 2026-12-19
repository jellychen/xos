/**
 * @file op-contort-context.h
 * @brief Op contort context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_OP_CONTORT_CONTEXT_H
#define TS_SURFACE_OPERATOR_DEFORMATION_OP_CONTORT_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "surface/mesh.h"
#include "position-drag.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief operation contort context for deformation editing.
 */
class OPContortContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation contort
     * context.
     * @param mesh Shared mesh handle.
     */
    OPContortContext(std::shared_ptr<Mesh> mesh);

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
         * @brief Contribution to the weighted sum.
         */
        float weight_ = 0;
    };

    /**
     * @brief Retrieves the rotate angle.
     * @return Rotate angle.
     */
    float GetRotateAngle() const;

    /**
     * @brief Recomputes the twist from the original stroke coordinates.
     * @param angle Absolute twist angle in degrees.
     */
    void RotateTo(float angle);

private:

    /**
     * @brief Non-owning position identity and layout captured at initialization.
     */
    Detail::PositionDrag drag_;

    /**
     * @brief Initial values indexed by physical vertex slot. Deleted slots remain unused.
     */
    std::vector<V> vs_;

    /**
     * @brief Axis of rotation.
     */
    glm::vec3 axis_of_rotation_ = {1, 0, 0};

    /**
     * @brief Rotate angle.
     */
    float rotate_angle_ = 0;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
