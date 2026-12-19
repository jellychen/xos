/**
 * @file op-substantialize-context.h
 * @brief Op substantialize context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_OP_SUBSTANTIALIZE_CONTEXT_H
#define TS_SURFACE_OPERATOR_DEFORMATION_OP_SUBSTANTIALIZE_CONTEXT_H

#include "base/containers/noncopyable.h"
#include "shell-control.h"

#include <memory>
#include <vector>

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Edits both offsets relative to the original surface and guards against stale handles.
 */
class OPSubstantializeContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;
    friend struct Solidify;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation
     * substantialize context.
     * @param mesh Shared mesh handle.
     * @throws std::invalid_argument When the mesh is null.
     */
    OPSubstantializeContext(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Interactive vertex record retained for source compatibility.
     */
    using V = ShellControl;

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

    /**
     * @brief Validates both offsets together against the last accepted shell.
     * @param front Outward distance from the control mesh.
     * @param back Inward distance from the control mesh.
     * @return False on stale controls, nonfinite input or a missing normal, without changes.
     */
    [[nodiscard]] bool TrySetOffsets(float front, float back);

private:

    /**
     * @brief Weak position identity for undo and redo without keeping a mesh or its pages alive.
     */
    std::weak_ptr<const void> positions_;

    /**
     * @brief True for two consecutive generated layers with bounded displacement inputs.
     */
    bool packed_ = false;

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
