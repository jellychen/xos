/**
 * @file mirror-operators.cc
 * @brief Operator entry points for mirrored and ordinary editable cages.
 */

#include "mirror-editor.h"

#include "surface/operator/chamfer/e/op.h"
#include "surface/operator/deformation/op.h"
#include "surface/operator/edge/op.h"
#include "surface/operator/face/op.h"
#include "surface/operator/face/op-extrude-context.h"
#include "surface/operator/face/op-haulout-context.h"
#include "surface/operator/selection-marks.h"
#include "surface/operator/vertex/op.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace XOS::TS::Surface {

/**
 * @brief Routes point motion through a fixed-topology edit.
 * @param vertices Original vertex handles.
 * @param matrix Proposed object-space transformation.
 * @return Whether the transformation was accepted.
 */
bool MirrorEditor::Transform(std::span<const Vertex> vertices, const glm::mat4& matrix) {
    if (!Enabled()) {
        return cage_ && VertexOps::OP(cage_).Transform(vertices.data(), vertices.size(), matrix);
    }
    std::shared_ptr<Mesh> work;
    auto                  result = Project(vertices, matrix, work);
    return result && Publish(work, std::move(result));
}

/**
 * @brief Projects the selection once for both private previews and committed edits.
 * @param vertices Original control handles.
 * @param matrix Absolute transformation before clipping.
 * @param work Clipped control, populated only after successful evaluation.
 * @return Independent mirrored surface or null if the operation failed.
 */
std::shared_ptr<Mesh> MirrorEditor::Project(
    std::span<const Vertex> vertices,
    const glm::mat4&        matrix,
    std::shared_ptr<Mesh>&  work) const {
    if (!cage_ || vertices.empty()) {
        return {};
    }

    /*
     * Point, edge and typical polygon drags fit on the stack. Large selections
     * need exactly one target range and preserve the original handle order.
     */
    std::array<Point, 8>     local;
    std::unique_ptr<Point[]> buffer;
    if (vertices.size() > local.size()) {
        buffer = std::make_unique_for_overwrite<Point[]>(vertices.size());
    }
    auto* targets = buffer ? buffer.get() : local.data();
    for (size_t i = 0; i < vertices.size(); ++i) {
        const auto v = vertices[i];
        if (!cage_->Available(v)) {
            return {};
        }
        const auto p = matrix * glm::vec4(ToGLM(cage_->GetPosition(v)), 1.f);
        if (!std::isfinite(p.w) || p.w == 0) {
            return {};
        }
        targets[i] = Point(p.x / p.w, p.y / p.w, p.z / p.w);
    }
    return mirror_->Move(
        *cage_, work, vertices, {targets, vertices.size()}, motion_.get(), source_.get());
}

/**
 * @brief Transforms edge endpoints with the original operator's duplicate policy.
 * @param edges Original edge handles.
 * @param matrix Proposed object-space transformation.
 * @return Whether the transformation was accepted.
 */
bool MirrorEditor::Transform(std::span<const Edge> edges, const glm::mat4& matrix) {
    if (!Enabled()) {
        return cage_ && EdgeOps::OP(cage_).Transform(edges.data(), edges.size(), matrix);
    }
    if (!cage_ || edges.empty()) {
        return false;
    }
    if (edges.size() == 1) {
        if (!cage_->Available(edges.front())) {
            return false;
        }
        const auto       h = cage_->GetHalfedge(edges.front(), 0);
        const std::array pair{cage_->FromVertex(h), cage_->ToVertex(h)};
        return Transform(pair, matrix);
    }
    Detail::SelectionMarks seen;
    std::vector<Vertex>    vertices;
    vertices.reserve(2 * edges.size());
    for (auto edge : edges) {
        if (!cage_->Available(edge)) {
            return false;
        }
        const auto h = cage_->GetHalfedge(edge, 0);
        for (auto v : {cage_->FromVertex(h), cage_->ToVertex(h)}) {
            if (seen.Insert(v.Index())) {
                vertices.push_back(v);
            }
        }
    }
    return Transform(vertices, matrix);
}

/**
 * @brief Reuses the ordinary face-to-vertex selection before applying the transform.
 * @param faces Original face handles.
 * @param matrix Proposed object-space transformation.
 * @return Whether the transformation was accepted.
 */
bool MirrorEditor::Transform(std::span<const Face> faces, const glm::mat4& matrix) {
    std::vector<Vertex> vertices;
    if (Enabled() && (!cage_ || std::any_of(faces.begin(), faces.end(), [&](Face f) {
            return !cage_->Available(f);
        }))) {
        return false;
    }
    return cage_ &&
           FaceOps::OP(cage_).StatisticsAllVertices(faces.data(), faces.size(), vertices) &&
           Transform(vertices, matrix);
}

/**
 * @brief Uses open mirror strips only when the modifier is active.
 * @param faces Selected control polygons.
 * @param thickness Inset distance in model units.
 * @param boundary Include open edges when mirroring.
 * @return Whether the operation was accepted.
 */
bool MirrorEditor::Inset(std::span<const Face> faces, float thickness, bool boundary) {
    if (!cage_) {
        return false;
    }
    if (!Enabled()) {
        if (!std::isfinite(thickness) || Base::Equal(0.0f, thickness)) {
            return false;
        }
        auto context = std::make_shared<FaceOps::OPHauloutContext>(cage_);
        return FaceOps::OP(cage_).Inset(faces.data(), faces.size(), false, context) &&
               context->SetOffset(thickness);
    }
    auto work   = cage_->MakeSnapshot();
    auto result = mirror_->Offset(*work, faces, thickness, true, boundary, source_.get());
    return result && Publish(work, std::move(result));
}

/**
 * @brief Uses each disconnected region's own normal for a clipped extrusion.
 * @param faces Selected control region.
 * @param distance Signed translation.
 * @return Whether the operation was accepted.
 */
bool MirrorEditor::Extrude(std::span<const Face> faces, float distance) {
    if (!cage_) {
        return false;
    }
    if (!Enabled()) {
        if (!std::isfinite(distance) || distance == 0.0f) {
            return false;
        }
        auto context = std::make_shared<FaceOps::OPExtrudeContext>(cage_);
        return FaceOps::OP(cage_).Extrude(faces.data(), faces.size(), context) &&
               context->SetOffset(distance, true);
    }
    auto work   = cage_->MakeSnapshot();
    auto result = mirror_->Offset(*work, faces, distance, false, false, source_.get());
    return result && Publish(work, std::move(result));
}

/**
 * @brief Reflects a complete control-side ring instead of cutting the same loop twice.
 * @param edge Source edge.
 * @return Whether a ring was inserted.
 */
bool MirrorEditor::RingCut(Edge edge) {
    return Control([&](auto& work) { return EdgeOps::OP(work).RingCut(edge, nullptr).IsValid(); });
}

/**
 * @brief Presents seam edges to the bevel operator with both incident faces.
 * @param edges Selected original edges.
 * @param options Ordinary bevel parameters.
 * @return Whether the bevel and reconstructed control passed inspection.
 */
bool MirrorEditor::Bevel(std::span<const Edge> edges, const Chamfer::E::BevelOptions& options) {
    if (!cage_) {
        return false;
    }
    if (!Enabled()) {
        auto result = Chamfer::E::BevelEdges(cage_.get(), edges, &options);
        if (result) {
            *cage_ = *result;
            return true;
        }
        return false;
    }

    const Detail::ScopedRecycler scope;
    MirrorSelection              selection;
    selection.edges_.assign(edges.begin(), edges.end());
    bool closed = false;
    auto full   = BeginJoined(selection, closed);
    if (!full) {
        return false;
    }

    /*
     * BevelEdges already inspects the entire patch and forbids new open
     * sides. Recover directly from that exact result, then check the mirror.
     */
    auto result = Chamfer::E::BevelEdges(full.get(), selection.edges_, &options);
    return result && FinishJoined(*result, closed);
}

/**
 * @brief Subdivides the whole reflected cage so seam edges are interior stencils.
 * @param levels Number of subdivision levels.
 * @return Whether the subdivision was accepted.
 */
bool MirrorEditor::CatmullClark(int levels) {
    return Joined({}, [&](auto& work, const MirrorSelection&) {
        return FaceOps::OP(work).CatmullClark(levels);
    });
}

/**
 * @brief Includes all real neighbors on both sides when computing the smoothing weights.
 * @param iterations Number of smoothing iterations.
 * @param uniform Uniform weighting flag.
 * @return Whether the smoothing was accepted.
 */
bool MirrorEditor::Smoothing(unsigned iterations, bool uniform) {
    return Joined({}, [&](auto& work, const MirrorSelection&) {
        return DeformationOps::OP(work).Smoothing(iterations, uniform);
    });
}

}
