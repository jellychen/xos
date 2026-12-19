/**
 * @file op-chamfer-context.h
 * @brief Op chamfer context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_CHAMFER_CONTEXT_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_CHAMFER_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief operation chamfer context for vertex editing.
 */
class OPChamferContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation chamfer
     * context.
     * @param mesh Shared mesh handle.
     */
    OPChamferContext(std::shared_ptr<Mesh> mesh);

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
         * @brief Past-the-end position.
         */
        glm::vec3 end_ = {0, 0, 0};
    };

    /**
     * @brief Reports the current relative displacement.
     * @return Percent offset.
     */
    float PercentOffset() const;

    /**
     * @brief Updates the displacement relative to the reference length.
     * @param percentOffset Relative offset as a fraction of the reference length.
     */
    void SetPercentOffset(float percentOffset);

private:

    /**
     * @brief Offset of the percent.
     */
    float percent_offset_ = 0;

    /**
     * @brief Vs in storage order.
     */
    std::vector<V> vs_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;

    /**
     * @brief Reuses the selected vertex buffers across drag samples.
     */
    std::shared_ptr<Surface::Detail::VertexMotion> motion_;
};

}

#endif
