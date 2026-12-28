/** @file workplane.h
 * @brief Local construction coordinates shared by pointer picking and the viewport.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_WORKPLANE_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_WORKPLANE_H

#include "app/sr3d/model/surface/model.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
enum class PlaneSource {
    AUTO,
    XY,
    YZ,
    XZ,
    SELECTION,
    CAMERA
};

struct Workplane {
    PlaneSource source_{};
    PlaneFrame  base_{};
    double      offset_{};

    [[nodiscard]] bool Locked() const {
        return source_ != PlaneSource::AUTO;
    }

    [[nodiscard]] PlaneFrame OffsetFrame() const {
        auto frame = base_;
        frame.origin_ += offset_ * frame.Normal();
        return frame;
    }

    bool operator==(const Workplane&) const = default;
};

inline PlaneFrame PrincipalPlane(PlaneSource source, glm::dvec3 center) {
    switch (source) {
    case PlaneSource::YZ:
        return {
            center, {0, 1, 0},
             {0, 0, 1}
        };
    case PlaneSource::XZ:
        return {
            center, {1, 0, 0},
             {0, 0, 1}
        };
    default:
        return {
            center, {1, 0, 0},
             {0, 1, 0}
        };
    }
}

inline std::optional<PlaneFrame> OrientedPlane(glm::dvec3 origin, glm::dvec3 right, glm::dvec3 up) {
    auto normal = glm::cross(right, up);
    if (!(glm::length(normal) > 1.e-9 * glm::length(right) * glm::length(up))) {
        return {};
    }
    const auto u = glm::normalize(right);
    PlaneFrame frame{origin, u, glm::normalize(glm::cross(normal, u))};
    if (!frame.Valid()) {
        return {};
    }
    return frame;
}

inline std::optional<PlaneFrame> SelectionPlane(
    const SurfaceModel&     model,
    const SurfaceOperation& op) {
    if (op.source_ == ExtrudeSource::PROFILE && op.ids_.size() == 1 &&
        op.ids_[0] < model.Regions().size()) {
        const auto& p = model.Regions()[op.ids_[0]].plane_;
        return PlaneFrame{p.origin_, p.u_, p.v_};
    }
    if (op.source_ == ExtrudeSource::REGION && op.ids_.size() == 1 &&
        op.ids_[0] < model.sections_.size()) {
        const auto& p = model.sections_[op.ids_[0]].plane_;
        return PlaneFrame{p.origin_, p.u_, p.v_};
    }
    if (op.piece_ >= model.pieces_.size()) {
        return {};
    }
    const auto& piece = model.pieces_[op.piece_];
    if (op.domain_ == SurfaceDomain::FACE && op.ids_.size() == 1 &&
        op.ids_[0] < piece.planes_.size() && piece.planes_[op.ids_[0]]) {
        const auto& p = *piece.planes_[op.ids_[0]];
        return PlaneFrame{p.origin_, p.u_, p.v_};
    }
    if (op.domain_ == SurfaceDomain::POINT && op.ids_.size() == 3 &&
        std::ranges::all_of(op.ids_, [&](auto i) { return i < piece.points_.size(); })) {
        auto point = [&](int index) { return glm::dvec3(piece.points_[op.ids_[index]]); };
        return OrientedPlane(model.origin_ + point(0), point(1) - point(0), point(2) - point(0));
    }
    return {};
}

inline double PlaneSpan(const MeshVersion& source) {
    return std::max(.01, double(*std::max_element(source.size_.begin(), source.size_.end())));
}

// Project object snaps once when a drawing starts, never per mouse move.
inline SketchPlane
DrawingSupport(const MeshVersion& version, PlaneFrame frame, bool projectCurves) {
    auto plane = FreePlane(frame, PlaneSpan(version));
    // Strokes rank visible native entities in 3D, including the original
    // depth. Pre-projecting their vertices here creates invisible ghost snaps.
    if (!projectCurves) {
        return plane;
    }
    const auto& model = *version.surface_;
    auto        add   = [&](glm::vec3 point) {
        plane.snaps_.push_back(plane.Local(model.origin_ + glm::dvec3(point)));
    };
    for (const auto& piece : model.pieces_) {
        for (auto point : piece.points_) {
            add(point);
        }
        for (const auto& line : piece.edges_) {
            if (line.size() == 2) {
                add((line.front() + line.back()) * .5f);
            } else if (!line.empty()) {
                add(line[line.size() / 2]);
            }
        }
    }
    for (const auto& line : model.curves_) {
        if (line.empty()) {
            continue;
        }
        add(line.front());
        add(line.back());
    }
    return plane;
}
}
#endif
