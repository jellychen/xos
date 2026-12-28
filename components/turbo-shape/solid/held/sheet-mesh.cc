/**
 * @file sheet-mesh.cc
 * @brief Packs face selections without breaking the source UV or weld correspondence.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#include "held-sheet.h"

#include <algorithm>

namespace XOS::TS::Solid {

/**
 * @brief Reuses the source tessellation so retained patches agree exactly along every shared trim.
 * @param tolerance Chord and packing error budget.
 * @param origin Local packing origin.
 * @return Complete oriented sheet mesh or an explicit failure.
 */
RenderMesh HeldSheet::Triangulate(double tolerance, const glm::dvec3& origin) const {
    auto source = source_.Native().Triangulate(tolerance, origin);
    if (!source) {
        return source;
    }

    RenderMesh out;
    out.status_       = MeshStatus::TOPOLOGY;
    const auto labels = source.triangle_faces_.empty()
                            ? source_.Native().TriangleFaces()
                            : std::span<const std::uint32_t>(source.triangle_faces_);
    if (labels.size() != source.triangles_.size() ||
        source.positions_.size() != source.normals_.size() ||
        source.positions_.size() != source.uvs_.size() ||
        source.positions_.size() != source.weld_.size()) {
        return out;
    }
    /*
     * A complete flat selection can reuse the packed buffers. Polar grids
     * can leave unused UV corners, so keep the compaction pass for patches.
     */
    if (!source_.Native().Shell().geometry_ && !reversed_.empty() &&
        reversed_.size() == source_.Native().Counts().faces_ &&
        std::ranges::all_of(reversed_, [&](auto bit) { return bit == reversed_.front(); })) {
        if (source.triangle_faces_.empty()) {
            source.triangle_faces_.assign(labels.begin(), labels.end());
        }
        for (auto& id : source.triangle_faces_) {
            const auto mapped = topology_.Faces().Index(id);
            if (!mapped) {
                return out;
            }
            id = *mapped;
        }
        if (reversed_.front()) {
            for (auto& normal : source.normals_) {
                normal = -normal;
            }
            for (auto& t : source.triangles_) {
                std::swap(t.y, t.z);
            }
        }
        return source;
    }

    std::vector<std::uint32_t> local(source.positions_.size(), UINT32_MAX);
    std::vector<std::uint32_t> leaders(source.positions_.size(), UINT32_MAX);
    std::vector<unsigned char> drawn(reversed_.size());
    out.origin_    = source.origin_;
    out.deviation_ = source.deviation_;

    /*
     * The old weld leader might be on a discarded patch. Use the first
     * surviving member of each group without collapsing normal or UV splits.
     */
    for (std::size_t i = 0; i < source.triangles_.size(); ++i) {
        const auto face = topology_.Faces().Index(labels[i]);
        if (!face) {
            continue;
        }
        const bool flip = reversed_[*face];
        auto       t    = source.triangles_[i];
        for (unsigned j = 0; j < 3; ++j) {
            const auto k      = t[j];
            auto&      mapped = local[k];
            if (mapped == UINT32_MAX) {
                mapped      = std::uint32_t(out.positions_.size());
                auto& first = leaders[source.weld_[k]];
                if (first == UINT32_MAX) {
                    first = mapped;
                }
                out.positions_.push_back(source.positions_[k]);
                out.normals_.push_back(flip ? -source.normals_[k] : source.normals_[k]);
                out.uvs_.push_back(source.uvs_[k]);
                out.weld_.push_back(first);
            }
            t[j] = mapped;
        }
        if (flip) {
            std::swap(t.y, t.z);
        }
        drawn[*face] = 1;
        out.triangles_.push_back(t);
        out.triangle_faces_.push_back(*face);
    }
    if (out.triangles_.empty() || std::ranges::find(drawn, 0) != drawn.end()) {
        RenderMesh failure;
        failure.status_ = MeshStatus::TOPOLOGY;
        return failure;
    }
    out.status_ = MeshStatus::SUCCESS;
    return out;
}

}
