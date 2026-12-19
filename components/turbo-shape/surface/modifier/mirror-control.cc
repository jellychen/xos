/**
 * @file mirror-control.cc
 * @brief Adapts control-side operators without changing the underlying editing algorithms.
 */

#include "mirror-editor.h"

#include "surface/operator/edge/op.h"
#include "surface/operator/face/op.h"
#include "surface/operator/vertex/op.h"

namespace XOS::TS::Surface {

/**
 * @brief Applies mirror constraints after ordinary face flattening.
 * @param faces Source polygons.
 * @return Whether the projected cage was accepted.
 */
bool MirrorEditor::Planarization(std::span<const Face> faces) {
    if (Enabled()) {
        for (auto face : faces) {
            if (!cage_ || !cage_->Available(face)) {
                return false;
            }
        }
    }
    return Positions(
        [&](auto& work) { return FaceOps::OP(work).Planarization(faces.data(), faces.size()); });
}

/**
 * @brief Clips a control slide to its original side of the mirror plane.
 * @param sides Directed selection.
 * @param offset Relative slide parameter.
 * @return Whether the slide succeeded.
 */
bool MirrorEditor::Drift(std::span<const Halfedge> sides, float offset) {
    return Positions([&](auto& work) {
        return EdgeOps::OP(work).Drift(sides.data(), sides.size(), nullptr, offset);
    });
}

/**
 * @brief Returns a midpoint handle only after validating the complete edit.
 * @param edge Selected control edge.
 * @return Committed midpoint or an invalid handle.
 */
Vertex MirrorEditor::CenterSplit(Edge edge) {
    Vertex     midpoint;
    const bool accepted = Control([&](auto& work) {
        midpoint = EdgeOps::OP(work).CenterSplit(edge);
        return midpoint.IsValid();
    });
    return accepted ? midpoint : Vertex{};
}

/**
 * @brief Adds a matching chord to each reflected copy.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @return Committed control side or an invalid handle.
 */
Halfedge MirrorEditor::Connect(Vertex a, Vertex b) {
    Halfedge   side;
    const bool accepted = Control([&](auto& work) {
        side = VertexOps::OP(work).Connect(a, b);
        return side.IsValid();
    });
    return accepted ? side : Halfedge{};
}

/**
 * @brief Dissolves a control edge using the original polygon operator.
 * @param edge Original edge handle.
 * @return True on success.
 */
bool MirrorEditor::Dissolve(Edge edge) {
    return Control([&](auto& work) { return EdgeOps::OP(work).Dissolve(edge); });
}

/**
 * @brief Preserves the source point's mirror constraints when collapsing an edge.
 * @param side Directed control edge.
 * @param result Surviving control vertex, unchanged on rejection.
 * @return True after successful collapse.
 */
bool MirrorEditor::Collapse(Halfedge side, Vertex* result) {
    if (!Enabled()) {
        return cage_ && EdgeOps::OP(cage_).Collapse(side, result);
    }
    Vertex     target;
    const bool accepted = Control([&](auto& work) {
        if (!work->Available(side)) {
            return false;
        }
        const auto start = work->FromVertexPosition(side);
        if (!EdgeOps::OP(work).Collapse(side, &target)) {
            return false;
        }
        if (mirror_->clipping_) {
            work->SetPosition(target, mirror_->ClipPosition(start, work->GetPosition(target)));
        }
        return true;
    });
    if (accepted && result) {
        *result = target;
    }
    return accepted;
}

/**
 * @brief Deletes control vertices before evaluating reflected components.
 * @param vertices Selected points.
 * @return True on successful deletion.
 */
bool MirrorEditor::Delete(std::span<const Vertex> vertices) {
    return Control(
        [&](auto& work) { return VertexOps::OP(work).Delete(vertices.data(), vertices.size()); });
}

/**
 * @brief Deletes control edges before evaluating reflected components.
 * @param edges Selected edges.
 * @return True on successful deletion.
 */
bool MirrorEditor::Delete(std::span<const Edge> edges) {
    return Control(
        [&](auto& work) { return EdgeOps::OP(work).Delete(edges.data(), edges.size()); });
}

/**
 * @brief Deletes control polygons before evaluating reflected components.
 * @param faces Selected polygons.
 * @return True on successful deletion.
 */
bool MirrorEditor::Delete(std::span<const Face> faces) {
    return Control(
        [&](auto& work) { return FaceOps::OP(work).Delete(faces.data(), faces.size()); });
}

/**
 * @brief Reflects the original operator's tessellation.
 * @return True on successful triangulation.
 */
bool MirrorEditor::Triangulate() {
    return Control([](auto& work) { return FaceOps::OP(work).Triangulate(); });
}

/**
 * @brief Reflects refined control polygons and their shared seam points.
 * @param levels Number of refinement steps.
 * @return True on success.
 */
bool MirrorEditor::CoplanarSubdivision(int levels) {
    return Control([&](auto& work) { return FaceOps::OP(work).CoplanarSubdivision(levels); });
}

}
