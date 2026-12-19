/**
 * @file op-drift-context.h
 * @brief Op drift context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_DRIFT_CONTEXT_H
#define TS_SURFACE_OPERATOR_EDGE_OP_DRIFT_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/operator/drag-normals.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief operation drift context for edge editing.
 */
class OPDriftContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation drift
     * context.
     * @param mesh Shared mesh handle.
     */
    OPDriftContext(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Records the source and target position of one vertex for an interactive edit.
     */
    struct V {
        /**
         * @brief Vertex associated with this record.
         */
        Vertex vertex_;

        /**
         * @brief Start position.
         */
        glm::vec3 start_position_ = {0, 0, 0};

        /**
         * @brief Dir l.
         */
        glm::vec3 dir_l_ = {0, 0, 0};

        /**
         * @brief Dir r.
         */
        glm::vec3 dir_r_ = {0, 0, 0};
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
     * @brief Writes the selected vertices from the two original rails.
     * @param amount Signed rail distance in the range [-1,1].
     */
    void Apply(float amount);

    /**
     * @brief Local normal dependencies, empty when the mesh has no cached normals.
     */
    Surface::Detail::DragNormals normals_;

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
};

}

#endif
