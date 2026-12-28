/**
 * @file morph.cc
 * @brief Applies surface mappings to a checked, immutable solid.
 * @details C++20 adaptation of SolidCore deform_brep_by_surface. See solid/NOTICE.
 */

#include "held-kernel.h"
#include "morph-map.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Distinguishes an identity partial edit from one that moves unselected faces.
 * @param matrix Candidate rigid mapping.
 * @return True within the component tolerance of the original kernel.
 */
bool Identity(const glm::dmat4& matrix) {
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            if (!(std::abs(matrix[i][j] - double(i == j)) <= 1.e-14)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Rebuilds a planar source shell with mapped vertices, tensor faces and spline edges.
 * @param input Checked straight-edged original.
 * @param selected Face mask.
 * @param map Validated mapping between reference sheets.
 * @return An independently checked result or failure without modifying the input.
 */
Body Refit(
    const Body&                    input,
    std::span<const unsigned char> selected,
    const Detail::MorphMap&        map) {
    const auto& shell = input.Shell();
    if (shell.geometry_) {
        return {};
    }
    const auto&                points = shell.vertices_;
    std::vector<unsigned char> pinned(points.size());
    std::vector<glm::uvec2>    active;
    active.reserve(shell.edges_.size());
    const auto line = [&](glm::uvec2 v) {
        return Detail::MorphRegion{
            {points[v.x], points[v.y] - points[v.x], {}},
            {0., 0.},
            {1., 0.}
        };
    };
    for (const auto edge : shell.edges_) {
        const auto&      a = shell.uses_[edge.x];
        const auto&      b = shell.uses_[edge.y];
        const glm::uvec2 ends{a.vertex_, b.vertex_};
        const auto       left  = selected[shell.loops_[a.loop_].face_];
        const auto       right = selected[shell.loops_[b.loop_].face_];
        if (left && right) {
            active.push_back(ends);
        } else {
            pinned[ends.x] = pinned[ends.y] = 1;
            if (left != right && !Detail::MorphFixed(map, line(ends))) {
                return {};
            }
        }
    }
    auto vertices = points;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!pinned[i]) {
            const auto q = map.At(points[i]);
            if (!q) {
                return {};
            }
            vertices[i] = *q;
        }
    }

    std::vector<TrimmedFace> patches(shell.faces_.size());
    for (std::size_t i = 0; i < patches.size(); ++i) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        const auto& source = shell.faces_[i];
        auto&       patch  = patches[i];
        const auto  uses   = input.FaceEdges(i);
        if (uses.empty() || source.size_ != 1 || (selected[i] && uses.size() != 4)) {
            return {};
        }
        auto lo = uses.front().uv_, hi = lo;
        patch.outer_.reserve(uses.size());
        for (const auto& e : uses) {
            patch.outer_.push_back(e.vertex_);
            lo = glm::min(lo, e.uv_);
            hi = glm::max(hi, e.uv_);
        }
        if (selected[i]) {
            for (const auto& e : uses) {
                const auto uv = e.uv_;
                if ((uv.x != lo.x && uv.x != hi.x) || (uv.y != lo.y && uv.y != hi.y)) {
                    return {};
                }
            }
            patch.surface_ = Detail::MorphPatch(map, {source.plane_, lo, hi});
        } else {
            patch.surface_ = Surface::Plane(source.plane_);
        }
        if (!patch.surface_) {
            return {};
        }
    }
    std::vector<CurveEdge> curves;
    curves.reserve(active.size());
    for (const auto v : active) {
        auto curve = Detail::MorphEdge(map, line(v), vertices[v.x], vertices[v.y]);
        if (!curve) {
            return {};
        }
        curves.push_back({v, std::move(*curve)});
    }

    auto result = Body::FromPatches(vertices, patches, curves);
    // SolidCore's InfiniteRegionSwap exchanges the two regions of a reflected solid.
    // A single shell has only two choices. Recheck the opposite side in full if
    // the original side does not yield a certified positive volume.
    if (result.Status() == BodyStatus::PRECISION && active.size() == shell.edges_.size() &&
        !WorkScope::Cancelled()) {
        for (auto& patch : patches) {
            std::reverse(patch.outer_.begin() + 1, patch.outer_.end());
            patch.reversed_ = !patch.reversed_;
        }
        result = Body::FromPatches(vertices, patches, curves);
    }
    if (!result || !result.Shell().geometry_ ||
        !(result.Shell().geometry_->gap_ <= map.options_.tolerance_) || !(result.Volume() > 0.)) {
        return {};
    }
    return result;
}
}

/**
 * @brief Carries one body through a map between two oriented face rectangles.
 * @param target Immutable source solid.
 * @param base Reference solid or sheet.
 * @param baseFace Local index of the projection face.
 * @param control Destination solid or sheet.
 * @param controlFace Local index of the destination.
 * @param options Projection, orientation, tolerance and target selection.
 * @return A checked deformation or no result for invalid, torn or unsupported geometry.
 */
std::optional<HeldBody> HeldKernel::Morph(
    const HeldBody&  target,
    SheetView        base,
    std::size_t      baseFace,
    SheetView        control,
    std::size_t      controlFace,
    const HeldMorph& options) {
    const auto& source = target.Native();
    if (!source || WorkScope::Cancelled()) {
        return {};
    }
    const auto                 count = source.Shell().faces_.size();
    std::vector<unsigned char> selected(count, options.faces_.empty());
    for (const auto id : options.faces_) {
        if (id >= count) {
            return {};
        }
        selected[id] = 1;
    }
    const auto map = Detail::MorphMap::Create(base, baseFace, control, controlFace, options);
    if (!map || WorkScope::Cancelled()) {
        return {};
    }
    if (options.scale_ == 0.) {
        return target;
    }
    if (const auto matrix = map->Rigid(source)) {
        if (Identity(*matrix)) {
            return target;
        }
        if (std::ranges::find(selected, 0) == selected.end()) {
            return target.Moved(*matrix);
        }
    }
    auto result = Refit(source, selected, *map);
    if (!result || WorkScope::Cancelled()) {
        return {};
    }
    return Hold(std::move(result));
}

}
