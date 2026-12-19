/**
 * @file op-vertex-normal-offset-context.h
 * @brief Op vertex normal offset context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_OP_VERTEX_NORMAL_OFFSET_CONTEXT_H
#define TS_SURFACE_OPERATOR_DEFORMATION_OP_VERTEX_NORMAL_OFFSET_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"
#include "position-drag.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief operation vertex normal offset context for deformation editing.
 */
class OPVertexNormalOffsetContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation vertex normal
     * offset context.
     * @param mesh Shared mesh handle.
     */
    OPVertexNormalOffsetContext(std::shared_ptr<Mesh> mesh);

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
         * @brief Dir.
         */
        glm::vec3 dir_ = {1, 0, 0};
    };

    /**
     * @brief Returns the current displacement.
     * @return Offset.
     */
    float Offset() const;

    /**
     * @brief Updates the offset.
     * @param offset Displacement or starting offset.
     */
    void SetOffset(float offset);

private:

    /**
     * @brief Non-owning position identity and layout captured at initialization.
     */
    Detail::PositionDrag drag_;

    /**
     * @brief Offset from the reference position.
     */
    float offset_ = 0;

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
