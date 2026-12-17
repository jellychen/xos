/**
 * @file op-extrusion-context.h
 * @brief Op extrusion context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_EXTRUSION_CONTEXT_H
#define TS_SURFACE_OPERATOR_EDGE_OP_EXTRUSION_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief operation extrusion context for edge editing.
 */
class OPExtrusionContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation extrusion
     * context.
     * @param mesh Shared mesh handle.
     */
    OPExtrusionContext(std::shared_ptr<Mesh> mesh);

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
     * @brief Provides the faces in storage or incident order.
     * @return Range borrowing the stored faces.
     */
    const std::vector<Face>& Faces() const;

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
     * @brief Offset from the reference position.
     */
    float offset_ = 0;

    /**
     * @brief Vs in storage order.
     */
    std::vector<V> vs_;

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;

    /**
     * @brief Last published state used to detect unrelated edits or history navigation.
     */
    std::shared_ptr<const Mesh> expected_;
};

}

#endif
