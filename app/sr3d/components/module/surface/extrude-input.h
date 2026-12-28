#pragma once
#include "sketch-input.h"
#include "workplane.h"

namespace XOS::Sr3d::Detail {
// The temporary drawing plane follows the depth of the first click. A locked
// construction plane instead keeps its origin, offset and grid coordinates.
inline std::optional<glm::dvec3> ExtrudeCanvasPoint(
    const Workplane& work, std::optional<PlaneFrame> camera, glm::dvec3 origin,
    std::optional<glm::dvec3> anchor, glm::dmat4 clip, glm::dvec2 size,
    glm::dvec2 cursor, bool grid, double step) {
    if (!(cursor.x >= 0 && cursor.y >= 0 && cursor.x < size.x && cursor.y < size.y) ||
        (grid && !(step > 0. && std::isfinite(step)))) return {};
    if (work.Locked()) {
        camera = work.OffsetFrame();
    } else if (camera && anchor) {
        camera->origin_ = origin + *anchor;
    }
    if (!camera) return {};
    const auto plane = FreePlane(*camera);
    auto uv = SketchHit(plane, origin, clip, size, cursor, grid, false, step);
    if (!uv) return {};
    return plane.Point(*uv) - origin;
}

struct ExtrudePointer {
    std::optional<glm::dvec3> point_, down_;
    std::optional<glm::vec2> press_;

    void Press(glm::vec2 screen, bool first) {
        press_ = screen;
        down_ = first ? point_ : std::nullopt;
    }

    struct Pick {
        std::optional<glm::dvec3> from_, to_;
    };

    [[nodiscard]] Pick Release(glm::vec2 screen) {
        Pick pick;
        if (press_ && point_) {
            if (glm::distance(*press_, screen) >= 3.f) pick.from_ = down_;
            pick.to_ = down_ && !pick.from_ ? down_ : point_;
        }
        *this = {};
        return pick;
    }
};
}
