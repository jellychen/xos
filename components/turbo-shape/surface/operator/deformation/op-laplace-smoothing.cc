/**
 * @file op-laplace-smoothing.cc
 * @brief Op laplace smoothing for halfedge mesh.
 */

#include "op.h"

#include "op-laplace-smoothing-context.h"
#include "base/parallel/parallel.h"

#include <atomic>
#include <memory>

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Applies the laplace smoothing operation to the current selection.
 * @param percent Relative amount as a fraction of the reference value.
 * @param context Shared operation laplace smoothing context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::LaplaceSmoothing(float percent, std::shared_ptr<OPLaplaceSmoothingContext> context) {
    if (!mesh_ || !std::isfinite(percent) || (context && context->related_mesh_ != mesh_)) {
        return false;
    }

    /*
     * Capture both the edit and its drag parameters privately. A failed
     * candidate must not replace the previous slider state or mesh version.
     */
    percent = std::clamp(percent, 0.0f, 1.0f);
    std::vector<OPLaplaceSmoothingContext::V> changes;
    if (context) {
        changes.reserve(mesh_->VerticesCount());
    }

    const bool applied = mesh_->EditPositions([&](VertexProperty<Point> positions) {
        /*
         * Resolve each COW page once. Changes on a private page remain visible
         * to later vertices in Gauss-Seidel order. Keep zero-strength edits
         * read-only, including when a context needs the target positions.
         */
        const bool                                     move          = !Base::IsZero(percent);
        const bool                                     dense         = !mesh_->HasGarbage();
        const auto                                     vertexSlots   = mesh_->VerticesSize();
        const auto                                     halfedgeSlots = mesh_->HalfedgesSize();
        std::vector<const Mesh::HalfedgeConnectivity*> links;
        std::vector<Point*>                            points;
        links.reserve((halfedgeSlots + kSegmentCellSize - 1) / kSegmentCellSize);
        for (size_t i = 0; i < halfedgeSlots; i += kSegmentCellSize) {
            links.push_back(&mesh_->hconn_[Halfedge(i)]);
        }
        if (move) {
            points.reserve((vertexSlots + kSegmentCellSize - 1) / kSegmentCellSize);
            for (size_t i = 0; i < vertexSlots; i += kSegmentCellSize) {
                points.push_back(&positions(Vertex(i)));
            }
        }
        const auto position = [&](Vertex v) -> const Point& {
            return move ? points[v.Index() / kSegmentCellSize][v.Index() % kSegmentCellSize]
                        : mesh_->GetPosition(v);
        };
        const auto link = [&](Halfedge h) -> const auto& {
            return links[h.Index() / kSegmentCellSize][h.Index() % kSegmentCellSize];
        };

        /*
         * Edge lengths use the unmodified mesh. Preserve both the original
         * square-root rounding and the double precision weight division.
         */
        static_assert(kSegmentCellSize % 2 == 0);
        auto              weights = std::make_unique_for_overwrite<double[]>(mesh_->EdgesSize());
        std::atomic<bool> valid{true};
        Base::ParallelFor(links.size(), 16, [&](size_t page) {
            const auto* pairs = links[page];
            const auto  first = page * kSegmentCellSize;
            const auto  count = std::min(kSegmentCellSize, halfedgeSlots - first);
            for (size_t i = 0; i < count; i += 2) {
                const auto edge = (first + i) / 2;
                if (!dense && mesh_->IsDeleted(Edge(edge))) {
                    continue;
                }
                const float length =
                    Distance(position(pairs[i].vertex_), position(pairs[i + 1].vertex_));
                const float squared = length * length;
                if (!(squared > 0) || !std::isfinite(squared)) {
                    valid.store(false, std::memory_order_relaxed);
                    return;
                }
                weights[edge] = 1.0 / squared;
            }
        });
        if (!valid.load(std::memory_order_relaxed)) {
            return false;
        }

        /*
         * Gather each fan once. Reuse its storage even at high-valence poles.
         * Changing the vertex order or accumulating the weighted numerator
         * before normalizing would change the resulting floating-point bits.
         */
        std::vector<Halfedge> fan;
        fan.reserve(8);
        for (auto v : mesh_->Vertices()) {
            const auto first = mesh_->GetHalfedge(v);
            if (!first.IsValid()) {
                continue;
            }
            fan.clear();
            float total = 0;
            auto  h     = first;
            do {
                fan.push_back(h);
                total += weights[h.Index() / 2];
                h = link(mesh_->OppositeHalfedge(h)).next_halfedge_;
            } while (h != first);
            if (!std::isfinite(total) || !(total > 0)) {
                return false;
            }

            Point sum(0, 0, 0);
            for (const auto side : fan) {
                sum += position(link(side).vertex_) * (weights[side.Index() / 2] / total);
            }
            const auto target = ToGLM(sum);
            if (!std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z)) {
                return false;
            }
            const auto start = ToGLM(position(v));
            if (context) {
                changes.push_back({v, start, target});
            }
            if (move) {
                const auto p = (1 - percent) * start + percent * target;
                if (p != start) {
                    points[v.Index() / kSegmentCellSize][v.Index() % kSegmentCellSize] =
                        Point(p.x, p.y, p.z);
                }
            }
        }

        return true;
    });
    if (!applied) {
        return false;
    }
    if (context) {
        context->percent_offset_ = percent;
        context->vs_             = std::move(changes);
        context->drag_.Bind(*mesh_, context->vs_);
    }
    return true;
}

}
