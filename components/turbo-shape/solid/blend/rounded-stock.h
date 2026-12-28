/**
 * @file rounded-stock.h
 * @brief Recognizes rectangular stock with one full-length quarter-cylinder edge.
 */

#ifndef TS_SOLID_BLEND_ROUNDED_STOCK_H
#define TS_SOLID_BLEND_ROUNDED_STOCK_H

#include "blend.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Exact stock limits and signed radial directions of a convex corner.
 */
struct RoundedStock {
    /* Cartesian limits, two outward radial signs and axial coordinate index. */
    glm::dvec3 low_, high_, corner_;
    int        axis_;
    double     radius_;

    /**
     * @brief Rebuilds a rectangular subinterval, retaining the original rounded edge if present.
     * @param axis Coordinate of the new planar boundary.
     * @param upper Whether to replace the upper bound.
     * @param position New coordinate strictly beyond the opposite boundary.
     * @return Closed part or failure if the plane clips the circular section.
     */
    [[nodiscard]] Body Resize(int axis, bool upper, double position) const {
        auto low = low_, high = high_;
        (upper ? high : low)[axis] = position;
        const auto size            = high - low;
        if (!(size[axis] > 0.)) {
            return {};
        }
        const auto block = Box(size, low);
        if (!block) {
            return {};
        }
        if (axis != axis_) {
            const auto clearance =
                corner_[axis] > 0. ? high_[axis] - position : position - low_[axis];
            if (!(clearance > radius_)) {
                return {};
            }
            if (upper == (corner_[axis] > 0.)) {
                return block;
            }
        }

        /*
         * Box numbering can differ from the imported shell. Locate the generator
         * by its endpoints instead of carrying a stale source edge number.
         */
        for (std::size_t i = 0; i < block.Shell().edges_.size(); ++i) {
            const auto ends = block.EdgeVertices(i).value();
            const auto a = block.Shell().vertices_[ends.x], b = block.Shell().vertices_[ends.y];
            if (a[axis_] == b[axis_]) {
                continue;
            }
            bool match = true;
            for (int j = 0; j < 3; ++j) {
                if (j != axis_) {
                    match &= a[j] == (corner_[j] > 0. ? low[j] + size[j] : low[j]);
                }
            }
            if (match) {
                return Fillet(block, i, radius_);
            }
        }
        return {};
    }
};

/**
 * @brief Identifies a complete quarter roll bounded by six coordinate planes.
 * @param body Immutable input with certified patch incidence.
 * @return Stock dimensions or no match for trimmed, tilted or compound corners.
 */
[[nodiscard]] inline std::optional<RoundedStock> ReadRoundedStock(const Body& body) {
    const auto& shell = body.Shell();
    const auto& geo   = shell.geometry_;
    if (!geo || shell.faces_.size() != 7 || shell.vertices_.size() != 10 ||
        shell.edges_.size() != 15 || shell.loops_.size() != 7 ||
        std::ranges::count_if(geo->curves_, [](const auto& c) { return c.has_value(); }) != 2) {
        return {};
    }
    auto low = shell.vertices_.front(), high = low;
    for (auto point : shell.vertices_) {
        low  = glm::min(low, point);
        high = glm::max(high, point);
    }
    const AxialForm* roll   = nullptr;
    unsigned         planes = 0;
    for (std::size_t i = 0; i < shell.faces_.size(); ++i) {
        const auto& surface = geo->surfaces_[i];
        if (const auto* plane = std::get_if<PlaneForm>(surface.Form())) {
            const auto normal = glm::cross(plane->du_, plane->dv_);
            for (int j = 0; j < 3; ++j) {
                if (normal[j] != 0. && normal[(j + 1) % 3] == 0. && normal[(j + 2) % 3] == 0.) {
                    const bool upper = (normal[j] > 0.) != bool(geo->reversed_[i]);
                    if (plane->origin_[j] == (upper ? high[j] : low[j])) {
                        planes |= 1u << (2 * j + upper);
                    }
                }
            }
            continue;
        }
        const auto& ranges = surface.Domain().range_;
        if (roll || geo->reversed_[i] || !(roll = surface.CylinderSupport()) ||
            ranges[0] != glm::dvec2(0., 1.) || ranges[1] != glm::dvec2(0., roll->height_)) {
            return {};
        }
        const auto& loop  = shell.loops_[shell.faces_[i].first_];
        unsigned    sides = 0;
        for (unsigned k = 0; k < loop.size_; ++k) {
            const auto use  = loop.first_ + k;
            const auto side = geo->sides_[use];
            if (side >= 4 || geo->curves_[shell.uses_[use].edge_].has_value() != (side < 2)) {
                return {};
            }
            sides |= 1u << side;
        }
        if (sides != 15 || loop.size_ != 4) {
            return {};
        }
    }
    if (planes != 63 || !roll) {
        return {};
    }
    const auto corner = roll->x_ + glm::cross(roll->z_, roll->x_);
    const auto size   = high - low;
    int        axis   = -1;
    for (int j = 0; j < 3; ++j) {
        if (std::abs(roll->z_[j]) == 1. && corner[j] == 0.) {
            axis = j;
            if (roll->height_ != size[j] ||
                roll->origin_[j] != (roll->z_[j] > 0. ? low[j] : high[j])) {
                return {};
            }
        } else if (
            roll->z_[j] != 0. || std::abs(corner[j]) != 1. || !(size[j] > roll->radius_) ||
            roll->origin_[j] != (corner[j] > 0. ? high[j] : low[j]) - corner[j] * roll->radius_) {
            return {};
        }
    }
    const auto loss = roll->height_ * roll->radius_ * roll->radius_ * (1. - std::numbers::pi / 4.);
    if (axis < 0 ||
        !(std::abs(body.Volume() - (size.x * size.y * size.z - loss)) < body.Volume() * 1.e-9)) {
        return {};
    }
    return RoundedStock{low, high, corner, axis, roll->radius_};
}

}

#endif
