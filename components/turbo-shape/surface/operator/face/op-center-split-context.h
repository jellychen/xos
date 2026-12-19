/**
 * @file op-center-split-context.h
 * @brief Op center split context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_OP_CENTER_SPLIT_CONTEXT_H
#define TS_SURFACE_OPERATOR_FACE_OP_CENTER_SPLIT_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/operator/drag-normals.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief operation center split context for face editing.
 */
class OPCenterSplitContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation center split
     * context.
     * @param mesh Shared mesh handle.
     */
    OPCenterSplitContext(std::shared_ptr<Mesh> mesh);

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
    };

    /**
     * @brief Checks whether the operation center split context contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Returns the current displacement.
     * @return Offset.
     */
    float Offset() const;

    /**
     * @brief Moves the split centers relative to their original positions.
     * @param offset Signed distance along each initial face normal.
     * @return False for a stale selection, unchanged parameter or nonfinite target.
     */
    bool SetOffset(float offset);

private:

    /**
     * @brief Vs in storage order.
     */
    std::vector<V> vs_;

    /**
     * @brief Normal slots affected by the captured centers.
     */
    Surface::Detail::DragNormals normals_;

    /**
     * @brief Offset from the reference position.
     */
    float offset_ = 0;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;

    /**
     * @brief Verifies that the stored handles still reference this selection.
     * @return False when another operation has removed or replaced a split center.
     */
    [[nodiscard]] bool HasCenters() const;
};

}

#endif
