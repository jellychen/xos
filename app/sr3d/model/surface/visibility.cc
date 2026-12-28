/** @file visibility.cc
 * @brief Share a compact tessellation between drawing, ray picking and snapping.
 */
#include "model.h"
#include "components/nerion/scene/geometry.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
SurfaceVersion VisibleSurface(const MeshVersion& source, std::span<const uint8_t> hidden) {
    // Keep native piece ids stable even when an entire intervening piece is hidden.
    auto        version  = std::make_shared<MeshVersion>(source);
    const auto& original = *source.surface_;
    auto        model    = std::make_shared<SurfaceModel>();
    model->exact_        = original.exact_;
    model->source_       = original.source_;
    model->origin_       = original.origin_;
    model->curves_       = original.curves_;
    model->sections_     = original.sections_;
    model->pieces_.resize(original.pieces_.size());
    auto                        cage = std::make_shared<Cage>();
    std::vector<Nerion::Vertex> vertices;
    const auto&                 input    = source.display_->Vertices();
    const auto&                 old      = *source.cage_;
    const auto                  retained = original.history_.empty() ? std::vector<uint32_t>{}
                                                                     : original.history_.back().RetainedTools();
    for (size_t i = 0; i < original.pieces_.size(); ++i) {
        auto&       dest  = model->pieces_[i];
        const auto& piece = original.pieces_[i];
        dest.first_       = cage->corners_.size() / 3;
        if ((i < hidden.size() && hidden[i]) || piece.triangle_faces_.empty()) {
            continue;
        }
        const auto first = dest.first_;
        dest             = piece;
        dest.first_      = first;
        const auto range = std::span(old.corners_)
                               .subspan(size_t(piece.first_) * 3, piece.triangle_faces_.size() * 3);
        // The display builder emits a disjoint contiguous vertex span per piece.
        const auto [lo, hi]   = std::ranges::minmax(range);
        const uint32_t offset = vertices.size();
        vertices.insert(vertices.end(), input.begin() + lo, input.begin() + hi + 1);
        cage->points_.insert(
            cage->points_.end(), old.points_.begin() + lo, old.points_.begin() + hi + 1);
        for (uint32_t id : range) {
            cage->corners_.push_back(offset + (id - lo));
        }
        for (size_t j = 0; j < piece.triangle_faces_.size(); ++j) {
            cage->offsets_.push_back(cage->offsets_.back() + 3);
        }
    }
    // An empty cage still permits curve picks and new strokes. The viewport
    // suppresses the material mesh in this case, avoiding an empty GPU buffer.
    if (!vertices.empty()) {
        auto geometry = std::make_shared<Nerion::Geometry>(std::move(vertices), cage->corners_);
        if (!retained.empty()) {
            for (size_t i = 0; i < model->pieces_.size(); ++i) {
                const auto& p = model->pieces_[i];
                if (!p.triangle_faces_.empty()) {
                    geometry->AddGroup(
                        3 * p.first_,
                        3 * p.triangle_faces_.size(),
                        std::ranges::binary_search(retained, i) ? 1 : 0);
                }
            }
        }
        version->display_ = std::move(geometry);
    }
    version->cage_    = std::move(cage);
    version->surface_ = std::move(model);
    return version;
}
}
