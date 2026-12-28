/**
 * @file region.cc
 * @brief Evaluate projected masks in logical viewport coordinates.
 */
#include "region.h"
#include "sculpter/sculpter.h"
#include <glm/matrix.hpp>
#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Sculpter {
size_t ProjectedMask::Band(double y) const {
    return size_t(
        std::clamp((y - min_.y) / (max_.y - min_.y) * rows_.size(), 0., double(rows_.size() - 1)));
}

ProjectedMask::ProjectedMask(const MaskOutline& outline, const MaskCamera& camera, int symmetry)
    : camera_(camera), axes_(symmetry & 7) {
    const auto& points = outline.points_;
    if (outline.shape_ < MaskShape::BOX || outline.shape_ > MaskShape::LASSO ||
        points.size() < (outline.shape_ == MaskShape::LASSO ? 3u : 2u) || points.size() > 1024) {
        return;
    }
    min_ = max_ = points.front();
    for (glm::dvec2 p : points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return;
        }
        min_ = glm::min(min_, p);
        max_ = glm::max(max_, p);
    }
    if (max_.x - min_.x < 3 || max_.y - min_.y < 3) {
        return;
    }
    shape_ = outline.shape_;
    if (shape_ == MaskShape::LASSO) {
        for (size_t i = 0; i < points.size(); ++i) {
            glm::dvec2 a = points[i], b = points[(i + 1) % points.size()];
            if (a.y == b.y) {
                continue;
            }
            if (a.y > b.y) {
                std::swap(a, b);
            }
            const Crossing crossing{a.y, b.y, a.x, (b.x - a.x) / (b.y - a.y)};
            for (size_t row = Band(a.y); row <= Band(b.y); ++row) {
                rows_[row].push_back(crossing);
            }
        }
    }
}

bool ProjectedMask::Hit(glm::dvec3 local, const Visibility& visibility) const {
    const auto p = camera_.clip_ * glm::vec4(glm::vec3(local), 1.f);
    if (!(p.w > 0 && p.z >= -p.w && p.z <= p.w)) {
        return false;
    }
    const auto q = (glm::vec2(p) * glm::vec2(.5f, -.5f) / p.w + .5f) * camera_.size_;
    if (!(q.x >= min_.x && q.y >= min_.y && q.x <= max_.x && q.y <= max_.y)) {
        return false;
    }
    if (shape_ == MaskShape::ELLIPSE) {
        const auto delta = (2. * glm::dvec2(q) - min_ - max_) / (max_ - min_);
        if (glm::dot(delta, delta) > 1.) {
            return false;
        }
    } else if (shape_ == MaskShape::LASSO) {
        bool inside = false;
        for (const auto& edge : rows_[Band(q.y)]) {
            if (q.y >= edge.bottom_ && q.y < edge.top_ &&
                q.x < edge.x_ + (q.y - edge.bottom_) * edge.slope_) {
                inside = !inside;
            }
        }
        if (!inside) {
            return false;
        }
    }
    return !visibility || visibility(local);
}

ProjectedMask::Visibility ProjectedMask::Visible(const Session& session) const {
    auto query = session.FreezeRaycast();
    if (!query || !Valid() || camera_.through_) {
        return {};
    }
    // Freeze the exact source version while the worker builds the new mask.
    // Both projections use the segment from the near plane to the vertex.
    const glm::dmat4 clip(camera_.clip_);
    const auto       column = glm::inverse(clip)[2];
    return [clip, column, query = std::move(query)](glm::dvec3 point) {
        const auto local     = glm::dvec4(point, 1);
        const auto projected = clip * local;
        if (!(projected.w > 0) || std::abs(projected.x) > projected.w ||
            std::abs(projected.y) > projected.w || std::abs(projected.z) > projected.w) {
            return false;
        }
        const auto start = local - column * (projected.z + projected.w);
        if (!(start.w > 0)) {
            return false;
        }
        const auto origin  = glm::dvec3(start) / start.w;
        const auto segment = point - origin;
        const auto hit     = query(origin, segment);
        // Same target bias as the cold occlusion path, in model units.
        return !hit || hit->distance_ >= glm::length(segment) * (1. - 1.e-6);
    };
}

bool ProjectedMask::Contains(glm::dvec3 local, const Visibility& visibility) const {
    if (!Valid() || (!camera_.through_ && !visibility)) {
        return false;
    }
    if (Hit(local, visibility)) {
        return true;
    }
    for (int axes = axes_; axes; axes = (axes - 1) & axes_) {
        if (Hit({axes & 1 ? -local.x : local.x,
                 axes & 2 ? -local.y : local.y,
                 axes & 4 ? -local.z : local.z},
                visibility)) {
            return true;
        }
    }
    return false;
}
}
