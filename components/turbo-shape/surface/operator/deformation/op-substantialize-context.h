/**
 * @file op-substantialize-context.h
 * @brief Op substantialize context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_OP_SUBSTANTIALIZE_CONTEXT_H
#define TS_SURFACE_OPERATOR_DEFORMATION_OP_SUBSTANTIALIZE_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief operation substantialize context for deformation editing.
 */
class OPSubstantializeContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation
     * substantialize context.
     * @param mesh Shared mesh handle.
     */
    OPSubstantializeContext(std::shared_ptr<Mesh> mesh);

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
         * @brief Normal direction in model space.
         */
        glm::vec3 normal_ = {1, 0, 1};
    };

    /**
     * @brief Adds the front vertex.
     * @param v Vertex handle in the active mesh.
     * @param start Initial position or index.
     * @param normal Normal direction in model space.
     */
    void AddFrontVertex(const Vertex& v, const glm::vec3& start, const glm::vec3& normal);

    /**
     * @brief Adds the back vertex.
     * @param v Vertex handle in the active mesh.
     * @param start Initial position or index.
     * @param normal Normal direction in model space.
     */
    void AddBackVertex(const Vertex& v, const glm::vec3& start, const glm::vec3& normal);

    /**
     * @brief Checks whether the operation substantialize context contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Updates the front vertices offset.
     * @param offset Displacement or starting offset.
     */
    void SetFrontVerticesOffset(float offset);

    /**
     * @brief Updates the back vertices offset.
     * @param offset Displacement or starting offset.
     */
    void SetBackVerticesOffset(float offset);

private:

    /**
     * @brief Front vertices in storage order, Back vertices in storage order.
     */
    std::vector<V> front_vertices_, back_vertices_;

    /**
     * @brief Offset of the front.
     */
    float front_offset_ = 0;

    /**
     * @brief Offset of the back.
     */
    float back_offset_ = 0;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
