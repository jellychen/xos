/**
 * @file op-laplace-smoothing.cc
 * @brief Op laplace smoothing for halfedge mesh.
 */

#include "op.h"

#include "op-laplace-smoothing-context.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Applies the laplace smoothing operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param context Shared operation laplace smoothing context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::LaplaceSmoothing(float percent, std::shared_ptr<OPLaplaceSmoothingContext> context) {
    if (!mesh_ || !std::isfinite(percent) || (context && context->related_mesh_ != mesh_) ||
        !mesh_->IsManifoldSurface()) {
        return false;
    }

    /*
     * Capture both the edit and its drag parameters privately. A failed
     * candidate must not replace the previous slider state or mesh version.
     */
    percent                                             = std::clamp(percent, 0.0f, 1.0f);
    auto                                      candidate = mesh_->MakeSnapshot();
    std::vector<OPLaplaceSmoothingContext::V> changes;
    if (context) {
        changes.reserve(mesh_->VerticesCount());
    }

    std::vector<float> edgesLength;
    edgesLength.resize(mesh_->EdgesSize(), -1);
    for (auto e : mesh_->Edges()) {
        edgesLength[e.Index()] = EdgeLength(*mesh_.get(), e);
    }

    /*
     * Preserve the original Gauss-Seidel order. Updated neighbors belong
     * to the private working version, while edge weights use the input.
     */
    for (auto v : mesh_->Vertices()) {
        if (mesh_->IsIsolated(v)) {
            continue;
        }

        auto  position  = ToGLM(mesh_->GetPosition(v));
        auto  h         = mesh_->GetHalfedge(v);
        float allWeight = 0;
        auto  current   = h;

        while (true) {
            auto l = edgesLength[mesh_->GetEdge(current).Index()];
            allWeight += 1.0 / std::powf(l, 2);
            auto next = mesh_->CwRotatedHalfedge(current);
            if (h == next) {
                break;
            }
            current = next;
        }

        Point targetPoint(0, 0, 0);
        current = h;
        while (true) {
            auto l = edgesLength[mesh_->GetEdge(current).Index()];
            auto w = 1.0 / std::powf(l, 2) / allWeight;
            targetPoint += candidate->GetPosition(mesh_->ToVertex(current)) * w;
            auto next = mesh_->CwRotatedHalfedge(current);
            if (h == next) {
                break;
            }
            current = next;
        }

        if (context) {
            OPLaplaceSmoothingContext::V change;
            change.vertex_ = v;

            change.start_ = position;

            change.target_ = ToGLM(targetPoint);

            changes.emplace_back(change);
        }

        if (!XOS::TS::Base::IsZero(percent)) {
            position = (1 - percent) * position + percent * ToGLM(targetPoint);

            candidate->SetPosition(v, Point(position.x, position.y, position.z));
        }
    }

    if (!mesh_->TryCommitPositions(*candidate)) {
        return false;
    }
    if (context) {
        context->percent_offset_ = percent;
        context->vs_             = std::move(changes);
        context->version_        = std::move(candidate);
    }
    return true;
}

}
