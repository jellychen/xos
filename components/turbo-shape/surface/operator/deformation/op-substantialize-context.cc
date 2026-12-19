/**
 * @file op-substantialize-context.cc
 * @brief Op substantialize context for halfedge mesh.
 */

#include "op-substantialize-context.h"

#include "position-drag.h"
#include "surface/algorithms/normals.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation substantialize
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPSubstantializeContext::OPSubstantializeContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
    positions_    = related_mesh_->ObservePositions();
}

/**
 * @brief Adds the front vertex.
 * @param v Vertex handle in the active mesh.
 * @param start Initial position or index.
 * @param normal Normal direction in model space.
 */
void OPSubstantializeContext::AddFrontVertex(
    const Vertex&    v,
    const glm::vec3& start,
    const glm::vec3& normal) {
    front_vertices_.push_back({v, start, normal});
    packed_ = false;
}

/**
 * @brief Adds the back vertex.
 * @param v Vertex handle in the active mesh.
 * @param start Initial position or index.
 * @param normal Normal direction in model space.
 */
void OPSubstantializeContext::AddBackVertex(
    const Vertex&    v,
    const glm::vec3& start,
    const glm::vec3& normal) {
    back_vertices_.push_back({v, start, normal});
    packed_ = false;
}

/**
 * @brief Checks whether the operation substantialize context contains no elements.
 * @return True when the active range is empty.
 */
bool OPSubstantializeContext::Empty() const {
    return front_vertices_.empty() && back_vertices_.empty();
}

/**
 * @brief Updates the front vertices offset.
 * @param offset Displacement or starting offset.
 */
void OPSubstantializeContext::SetFrontVerticesOffset(float offset) {
    static_cast<void>(TrySetOffsets(offset, back_offset_));
}

/**
 * @brief Updates the back vertices offset.
 * @param offset Displacement or starting offset.
 */
void OPSubstantializeContext::SetBackVerticesOffset(float offset) {
    static_cast<void>(TrySetOffsets(front_offset_, offset));
}

/**
 * @brief Moves only the layer whose absolute displacement changed.
 * @param front New distance along the original positive normal.
 * @param back New distance along the original negative normal.
 * @return True when both offsets are current and the shell remains valid.
 */
bool OPSubstantializeContext::TrySetOffsets(float front, float back) {
    if (Empty() || !std::isfinite(front) || !std::isfinite(back)) {
        return false;
    }
    front = std::max(0.f, front);
    back  = std::max(0.f, back);
    if (front == 0 && back == 0) {
        return false;
    }
    auto& mesh = *related_mesh_;
    if (!mesh.OwnsPositions(positions_)) {
        return false;
    }
    const bool moveFront = front != front_offset_;
    const bool moveBack  = back != back_offset_;
    const bool vertices  = mesh.HasVertexProperty("v:normal");
    const bool faces     = mesh.HasFaceProperty("f:normal");
    if ((vertices && !mesh.GetVertexProperty<Normal>("v:normal")) ||
        (faces && !mesh.GetFaceProperty<Normal>("f:normal"))) {
        return false;
    }
    if (!moveFront && !moveBack) {
        return true;
    }

    /*
     * Only automatically generated, contiguous layers can stream directly.
     * Check both manual ranges before writing either layer.
     */
    const auto evaluate = [](const V& sample, float offset) {
        return sample.start_ + Scalar(offset) * sample.normal_;
    };
    const bool stream = packed_ && mesh.VerticesSize() == mesh.VerticesCount() &&
                        mesh.VerticesSize() == front_vertices_.size() + back_vertices_.size() &&
                        std::max(front, back) <= Detail::PositionDrag::limit_;
    const auto valid = [&](const std::vector<V>& samples, float offset) {
        for (const auto& sample : samples) {
            const auto p = evaluate(sample, offset);
            if (!mesh.Available(sample.vertex_) || !std::isfinite(p.x) || !std::isfinite(p.y) ||
                !std::isfinite(p.z)) {
                return false;
            }
        }
        return true;
    };
    if (!stream && ((moveFront && !valid(front_vertices_, front)) ||
                    (moveBack && !valid(back_vertices_, back)))) {
        return false;
    }
    const auto move = [&](const std::vector<V>& samples, float offset) {
        if (stream) {
            Detail::PositionDrag::Write(mesh, samples, offset, evaluate);
            return;
        }
        for (const auto& sample : samples) {
            const auto p = evaluate(sample, offset);
            mesh.SetPosition(sample.vertex_, Point(p.x, p.y, p.z));
        }
    };
    if (moveFront) {
        move(front_vertices_, front);
    }
    if (moveBack) {
        move(back_vertices_, back);
    }
    if (!mesh.OwnsPositions(positions_)) {
        positions_ = mesh.ObservePositions();
    }
    front_offset_ = front;
    back_offset_  = back;
    return (!faces && !vertices) || RefreshEditNormals(mesh);
}

}
