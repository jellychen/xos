/**
 * @file rims.cc
 * @brief Applies a circular edge law to both half-charts in a single meridian.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "section.h"
#include "solid/construct/revolve.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Identifies the unique junction of a cap with the exterior or bore.
 * @param body Two-chart full turn.
 * @param edge Selected edge index.
 * @return Corner from zero to three or four for a seam or invalid pick.
 */
unsigned Rim(const Body& body, std::size_t edge) {
    const auto faces = body.EdgeFaces(edge);
    if (!faces) {
        return 4;
    }
    const auto cap = std::min(faces->x, faces->y), wall = std::max(faces->x, faces->y);
    if (cap > 1 || wall < 2) {
        return 4;
    }
    return wall < 4 ? 1 + cap : 3 * cap;
}
}

/**
 * @brief Turns the modified meridian of a cylinder, cone or tube.
 * @param body Source snapshot.
 * @param profile Borrowed axial laws.
 * @param edits Dimensions on the circular rims.
 * @return A verified closed candidate or an invalid handle.
 */
Body BlendRims(const Body& body, const RoundProfile& profile, std::span<const EdgeBlend> edits) {
    const auto&                wall = *profile.outer_;
    const auto                 top  = wall.origin_ + wall.height_ * wall.z_;
    const auto                 bore = profile.inner_ ? profile.inner_->radius_ : 0.;
    const std::array<Point, 4> corners{
        wall.origin_ + bore * wall.x_,
        wall.origin_ + wall.radius_ * wall.x_,
        top + wall.end_radius_ * wall.x_,
        top + bore * wall.x_};
    auto before = corners, after = corners;

    /*
     * A chart seam is artificial. A selection of either half propagates around the
     * complete tangent rim. Conflicting sizes on the two halves cannot be merged.
     */
    std::array<std::optional<Curve>, 4> cuts;
    std::array<Point, 4>                sizes{};
    std::array<bool, 12>                used{};
    const auto                          normal = glm::cross(wall.x_, wall.z_);
    for (const auto& edit : edits) {
        const auto i = Rim(body, edit.edge_);
        if (i >= 4 || edit.edge_ >= used.size() || used[edit.edge_]) {
            return {};
        }
        used[edit.edge_]  = true;
        const auto p      = corners[i];
        const auto a      = glm::normalize(corners[(i + 3) % 4] - p),
                   b      = glm::normalize(corners[(i + 1) % 4] - p);
        const auto cosine = glm::dot(a, b);
        const auto sizesHere =
            Setbacks(edit, cosine, glm::cross(normal, a).z >= glm::cross(b, normal).z);
        if (!(sizesHere.x > 0.) || (cuts[i] && sizesHere != sizes[i])) {
            return {};
        }
        sizes[i]  = sizesHere;
        before[i] = p + sizesHere.x * a;
        after[i]  = p + sizesHere.y * b;
        if (sizesHere.z > 0.) {
            const auto center = p + (sizesHere.x / (1. + cosine)) * (a + b);
            cuts[i]           = Curve::Arc(center, before[i] - center, normal, std::acos(-cosine));
        } else {
            cuts[i] = Curve::LineChecked(before[i], after[i]);
        }
        if (!cuts[i]) {
            return {};
        }
    }

    std::vector<Curve> chain;
    chain.reserve(8);
    for (unsigned i = 0; i < 4; ++i) {
        const auto next = (i + 1) % 4;
        if (cuts[i]) {
            chain.push_back(std::move(*cuts[i]));
        }
        if (!(glm::dot(before[next] - after[i], corners[next] - corners[i]) > 0.)) {
            return {};
        }
        auto side = Curve::LineChecked(after[i], before[next]);
        if (!side) {
            return {};
        }
        chain.push_back(std::move(*side));
    }
    return Revolve(chain, {wall.origin_, wall.z_});
}

}
