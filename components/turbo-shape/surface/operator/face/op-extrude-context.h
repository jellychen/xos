/**
 * @file op-extrude-context.h
 * @brief Op extrude context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_OP_EXTRUDE_CONTEXT_H
#define TS_SURFACE_OPERATOR_FACE_OP_EXTRUDE_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief operation extrude context for face editing.
 */
class OPExtrudeContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation extrude
     * context.
     * @param mesh Shared mesh handle.
     */
    OPExtrudeContext(std::shared_ptr<Mesh> mesh);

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
         * @brief Dir.
         */
        glm::vec3 dir_ = {0, 0, 0};

        /**
         * @brief Dir gain.
         */
        float dir_gain_ = 1.0;

        /**
         * @brief Dir uniform.
         */
        glm::vec3 dir_uniform_ = {0, 0, 0};

        /**
         * @brief Dir uniform gain.
         */
        float dir_uniform_gain_ = 1.0;
    };

    /**
     * @brief Checks whether the operation extrude context contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Returns the current displacement.
     * @return Last successfully committed offset, or zero before the first commit.
     */
    float Offset() const;

    /**
     * @brief Publishes a valid nonzero offset relative to the original selected faces.
     * @param offset Displacement or starting offset.
     * @param uniform Flag controlling uniform.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetOffset(float offset, bool uniform = false);

private:

    /**
     * @brief Unpublished zero-width walls retained until the first valid displacement.
     */
    std::shared_ptr<Mesh> pending_;

    /**
     * @brief Last accepted state, used to reject edits after external rollback or mutation.
     */
    std::shared_ptr<const Mesh> expected_;

    /**
     * @brief Start positions and directions for absolute displacement.
     */
    std::vector<V> vs_;

    /**
     * @brief Offset from the reference position.
     */
    float offset_ = 0;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
