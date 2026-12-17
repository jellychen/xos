/**
 * @file op-pullout-context.h
 * @brief Op pullout context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_PULLOUT_CONTEXT_H
#define TS_SURFACE_OPERATOR_EDGE_OP_PULLOUT_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief operation pullout context for edge editing.
 */
class OPPulloutContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation pullout
     * context.
     * @param mesh Shared mesh handle.
     */
    OPPulloutContext(std::shared_ptr<Mesh> mesh);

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
    };

    /**
     * @brief Updates the transform.
     * @param matrix Transformation matrix.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetTransform(const glm::mat4& matrix);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     * @return True if the requested operation succeeds.
     */
    bool Transform(const glm::mat4& matrix);

    /**
     * @brief Creates a new inserted faces.
     * @return Borrowed new inserted faces reference, valid while the underlying storage is
     *     unchanged.
     */
    const std::vector<Face>& NewInsertedFaces() const {
        return faces_;
    }

    /**
     * @brief Creates a new border edges.
     * @return Borrowed new border edges reference, valid while the underlying storage is
     *     unchanged.
     */
    const std::vector<Edge>& NewBorderEdges() const {
        return edges_;
    }

private:

    /**
     * @brief Applies an absolute or cumulative transform to an unpublished strip.
     * @param matrix Transformation in the current model space.
     * @param cumulative Start from the latest committed coordinates instead of the rim.
     * @return True when a complete, nondegenerate preview has been committed.
     */
    [[nodiscard]] bool Apply(const glm::mat4& matrix, bool cumulative);

    /**
     * @brief Staged topology before its first displacement, never exposed through the live mesh.
     */
    std::shared_ptr<Mesh> pending_;

    /**
     * @brief Rim vertices and their undisplaced positions.
     */
    std::vector<V> vs_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;

    /**
     * @brief Last published state used to detect unrelated edits or history navigation.
     */
    std::shared_ptr<const Mesh> expected_;

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;

    /**
     * @brief Edges in storage order.
     */
    std::vector<Edge> edges_;
};

}

#endif
