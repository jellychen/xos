#pragma once
#include "components/nerion/renderable/haft.h"
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <algorithm>
#include <cmath>
#include <optional>

namespace XOS::Sr3d::Detail {
// Keep the levers pointing away from one another even if the two distances
// are zero, or a signed extrusion reverses the order of the end planes.
inline void PlaceExtrusionHandles(
    Nerion::Haft& first,
    Nerion::Haft& second,
    glm::vec3     a,
    glm::vec3     b,
    glm::vec3     axisA,
    glm::vec3     axisB,
    double        span) {
    auto place = [](Nerion::Haft& h, glm::vec3 p, glm::vec3 d) {
        h.guide_ = true;
        h.SetPositionInfo({p.x, p.y, p.z}, {d.x, d.y, d.z});
        h.SetSize(52);
    };
    const float sign = span < 0. ? -1.f : 1.f;
    place(first, a, sign * axisA);
    place(second, b, -sign * axisB);
}

// Prefer the active field only where the two pick regions actually overlap.
inline bool PickReverseEnd(
    const Nerion::Haft&   first,
    const Nerion::Haft&   second,
    const Nerion::Camera& camera,
    Nerion::PixelSize     viewport,
    Nerion::Vec2          point,
    bool                  focused) {
    return second.Pick(camera, viewport, point) == Nerion::ControlHandle::HAFT &&
           (focused || first.Pick(camera, viewport, point) != Nerion::ControlHandle::HAFT);
}

// Place the 98 x 26 readout beside the projected guide. A centered grip
// also reserves its dial, including the outside pick band. If neither side
// fits, prefer hiding the duplicate readout to covering the active control.
inline std::optional<glm::vec2> GuideLabel(
    glm::vec2 pivot, glm::vec2 axis, glm::vec2 size, glm::vec4 panel = {}, float radius = 0.f) {
    const glm::vec2 normal =
        glm::length(axis) > .0001f ? glm::normalize(glm::vec2(axis.y, -axis.x)) : glm::vec2(1, 0);
    const glm::vec2 half(49, 13);
    const glm::vec2 lo(64, 6);
    const auto hi = size - glm::vec2(106, 88);
    if (hi.x < lo.x || hi.y < lo.y) return {};
    const float span = glm::dot(glm::abs(normal), half);
    const auto offset = normal * (span + std::max(14.f, radius));
    const auto center = pivot - half;
    const bool card = panel.z > panel.x && panel.w > panel.y;
    std::optional<glm::vec2> best;
    float travel = 0;
    for (float sign : {1.f, -1.f}) {
        const auto target = center + sign * offset;
        auto consider = [&](glm::vec2 candidate) {
            const auto p = glm::clamp(candidate, lo, hi);
            if (card && p.x < panel.z + 6 && p.x + 98 > panel.x - 6 &&
                        p.y < panel.w + 6 && p.y + 26 > panel.y - 6) return;
            if (std::abs(glm::dot(p - center, normal)) < span + 10.f) return;
            const auto nearest = glm::clamp(pivot, p, p + 2.f * half);
            if (glm::distance(pivot, nearest) < radius - .001f) return;
            const auto shift = glm::distance(p, target);
            if (!best || shift < travel) {
                best = p;
                travel = shift;
            }
        };
        consider(target);
        if (best && travel == 0.f) return best;
        // Slide to the nearest free panel edge when the opposite side is clipped.
        if (card) {
            for (float x : {panel.x - 104, panel.z + 6}) consider({x, target.y});
            for (float y : {panel.y - 32, panel.w + 6}) consider({target.x, y});
        }
    }
    return best;
}
}
