/**
 * @file op-bevel-context.h
 * @brief Op bevel context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_V_OP_BEVEL_CONTEXT_H
#define TS_SURFACE_OPERATOR_CHAMFER_V_OP_BEVEL_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief operation bevel context for chamfer editing.
 */
class OPBevelContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation bevel
     * context.
     * @param mesh Shared mesh handle.
     */
    OPBevelContext(std::shared_ptr<Mesh> mesh);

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
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetOffset(float offset);

private:

    /**
     * @brief Offset from the reference position.
     */
    float offset_ = 0;

    /**
     * @brief Exclusive upper bound on edge travel before neighboring cuts overlap.
     */
    float limit_ = 0;
    float maximum_ = 0;

    /**
     * @brief Source positions and directions for each inserted corner.
     */
    std::vector<V> vs_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
