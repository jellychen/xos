/** @file extrusion.h
 * @brief A transient region extrusion expands into ordinary exact edits for project replay.
 */
#ifndef APP_SR3D_MODEL_SURFACE_EXTRUSION_H
#define APP_SR3D_MODEL_SURFACE_EXTRUSION_H
#include "model.h"
#include <glm/geometric.hpp>
#include <algorithm>

namespace XOS::Sr3d::Detail {
enum class ExtrudeMode {
    NEW_BODY,
    UNION,
    CUT,
    INTERSECTION,
    SLICE
};

struct RegionExtrusion {
    ExtrudeMode           mode_ = ExtrudeMode::NEW_BODY;
    std::vector<uint32_t> targets_;
    bool                  keep_{};
    bool                  individual_{};
    bool                  automatic_{};
    static constexpr int kAutomatic = int(ExtrudeMode::SLICE) + 1;

    // Only a face on its own solid gives us an unambiguous inside/outside.
    // The stored second distance measures travel opposite to the handle.
    void Resolve(const SurfaceModel& model, const SurfaceOperation& op) {
        if (!automatic_ || !op.FaceExtrude() || op.ids_.size() != 1 ||
            op.piece_ >= model.pieces_.size()) return;
        const auto& planes = model.pieces_[op.piece_].planes_;
        const auto id = op.ids_.front();
        if (id >= planes.size() || !planes[id]) return;
        const auto n = planes[id]->normal_;
        const double alignment = glm::dot(op.extrude_axis_.value_or(n), n);
        const double a = alignment * op.amount_, b = -alignment * op.secondary_;
        // A wall outside the profile rising from its support touches the
        // original cap only along its rim. Joining would create a non-manifold edge.
        if (op.extrude_wall_ > 0. && std::min(a, b) >= 0.) {
            mode_ = ExtrudeMode::NEW_BODY;
            return;
        }
        mode_ = std::max(a, b) <= 0. && std::min(a, b) < 0. ? ExtrudeMode::CUT : ExtrudeMode::UNION;
    }
    bool                  operator==(const RegionExtrusion&) const = default;

    [[nodiscard]] bool Combining() const {
        return mode_ != ExtrudeMode::NEW_BODY;
    }

    // The appended solids are temporary cutters. No region ids enter the body index space.
    [[nodiscard]] SurfaceOperation Boolean(uint32_t first, size_t count) const {
        using T               = SurfaceTool;
        auto             tool = mode_ == ExtrudeMode::UNION          ? T::UNION
                                : mode_ == ExtrudeMode::INTERSECTION ? T::INTERSECT
                                                                     : T::CUT;
        SurfaceOperation op{
            tool, SurfaceDomain::BODY, targets_.empty() ? 0 : targets_.front(), targets_, 2, 1.};
        op.slice_   = mode_ == ExtrudeMode::SLICE;
        op.keep_    = keep_;
        op.targets_ = targets_.size();
        for (size_t i = 0; i < count; ++i) {
            op.ids_.push_back(first + i);
        }
        return op;
    }
};

// A selected corner sweeps along one shared direction. Store the resolved
// axis on each prism in history so replay does not depend on UI state.
inline std::optional<glm::dvec3> FaceSweepAxis(
    const SurfaceModel& model, const SurfaceOperation& op, bool individual) {
    if (!op.FaceExtrude() || op.piece_ >= model.pieces_.size() || op.ids_.empty()) return {};
    const auto& planes = model.pieces_[op.piece_].planes_;
    glm::dvec3 sum{};
    for (auto id : op.ids_) {
        if (id >= planes.size() || !planes[id]) return {};
        const auto n = planes[id]->normal_;
        if (!individual && glm::length(n - planes[op.ids_.front()]->normal_) > 1.e-8) return {};
        sum += n;
    }
    if (op.extrude_axis_) return op.extrude_axis_;
    if (!(glm::length(sum) > 1.e-8)) return {};
    return glm::normalize(sum);
}

inline bool CompatibleRegions(std::span<const CurveSection> regions, uint32_t anchor, uint32_t id) {
    if (anchor >= regions.size() || id >= regions.size()) {
        return false;
    }
    const auto& a = regions[anchor].plane_;
    const auto& b = regions[id].plane_;
    return glm::length(a.normal_ - b.normal_) < 1.e-8 &&
           std::abs(glm::dot(a.normal_, b.origin_ - a.origin_)) <= 1.e-7;
}

[[nodiscard]] SurfaceVersion ExtrudeRegions(
    const SurfaceModel&     source,
    const SurfaceOperation& op,
    const RegionExtrusion&  options);
}
#endif
