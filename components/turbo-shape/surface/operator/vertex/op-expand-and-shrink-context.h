/**
 * @file op-expand-and-shrink-context.h
 * @brief Op expand and shrink context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_EXPAND_AND_SHRINK_CONTEXT_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_EXPAND_AND_SHRINK_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/operator/vertex-motion.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief operation expand and shrink context for vertex editing.
 */
class OPExpandAndShrinkContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation expand and
     * shrink context.
     * @param mesh Shared mesh handle.
     */
    OPExpandAndShrinkContext(std::shared_ptr<Mesh> mesh);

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
        glm::vec3 dir_ = {0, 0, 0};
    };

    /**
     * @brief Returns the current displacement.
     * @return Offset.
     */
    float Offset() const {
        return offset_;
    }

    /**
     * @brief Updates the offset.
     * @param offset Displacement or starting offset.
     */
    [[gnu::always_inline]] void SetOffset(float offset) {
        if (vs_.size() != 1) {
            SetSelectionOffset(offset);
            return;
        }
        if (!std::isfinite(offset) || Base::Equal(offset_, offset)) {
            return;
        }
        const auto& v = vs_.front();
        if (Surface::Detail::VertexMotion::MoveOne(
                *related_mesh_,
                v.vertex_,
                v.start_ + v.dir_ * offset_,
                v.start_ + v.dir_ * offset)) {
            offset_ = offset;
        }
    }

private:

    /**
     * @brief Applies a common offset to all captured positions as one batch.
     * @param offset Absolute displacement from the start.
     */
    void SetSelectionOffset(float offset);

    /**
     * @brief Offset from the reference position.
     */
    float offset_ = 0;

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
