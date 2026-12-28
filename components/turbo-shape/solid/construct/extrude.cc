/**
 * @file extrude.cc
 * @brief Validates and orients placed sections for directed linear sweeps.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "extrude.h"
#include "linear-sweep.h"
#include "profile.h"
#include "sweep-order.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point                = glm::dvec3;
constexpr auto kDraftLimit = std::numbers::pi / 2. - 1.e-6;

/**
 * @brief Recovers the Euclidean point of a positive rational control.
 * @param p Homogeneous coordinate.
 * @return Unweighted spatial point.
 */
Point Cartesian(glm::dvec4 p) noexcept {
    return Point(p) / p.w;
}

/**
 * @brief Recognizes complete circles and coordinates their seams for a narrow annulus.
 * @param profile One closed circle or two concentric circles.
 * @param axis Unit travel direction.
 * @param height Normal travel.
 * @param offset Signed inward displacement of the rim.
 * @param epsilon Position resolution used to certify closure and a common center.
 * @param aligned Receives concentric loops with a shared radial seam for an inclined sweep.
 * @return Empty optional for a general sweep, otherwise the analytic result.
 */
std::optional<Body> RoundProfile(
    std::span<const Curve> profile,
    Point                  axis,
    double                 height,
    double                 offset,
    double                 epsilon,
    std::vector<Curve>&    aligned) {
    if (profile.size() > 2) {
        return {};
    }
    PlaneForm base;
    double    radius        = 0.;
    bool      perpendicular = true;
    for (unsigned i = 0; i < profile.size(); ++i) {
        const auto row = profile[i].Controls();
        if (row.size() < 7 ||
            glm::distance(Cartesian(row.front()), Cartesian(row.back())) > epsilon) {
            return {};
        }
        PlaneForm  frame;
        const auto r = Detail::CircularFrame(profile[i], frame);
        if (!(r > epsilon)) {
            return {};
        }
        const auto normal = glm::cross(frame.du_, frame.dv_);
        perpendicular &= glm::length(glm::cross(normal, axis)) <= 1.e-13;
        if (i) {
            if (glm::distance(base.origin_, frame.origin_) > epsilon) {
                return {};
            }
            if (perpendicular && offset == 0.) {
                return Tube(radius, r, height, base);
            }
            if (!(radius > r)) {
                return Body{};
            }
            /*
             * With unrelated seams, the inscribed cap polygons can cross even
             * when their concentric circles are disjoint. Rephase both closed
             * circles before subdivision. Never move a partial arc endpoint.
             */
            const auto z = glm::cross(base.du_, base.dv_);
            for (const auto size : {radius, r}) {
                auto circle = Curve::Arc(base.origin_, size * base.du_, z, 2. * std::numbers::pi);
                if (!circle) {
                    return Body{};
                }
                aligned.push_back(std::move(*circle));
            }
            return {};
        }
        if (glm::dot(axis, normal) < 0.) {
            frame.dv_ = -frame.dv_;
        }
        base   = frame;
        radius = r;
    }
    if (!perpendicular) {
        return {};
    }
    return Frustum(radius, radius - offset, height, base);
}

/**
 * @brief Orients curve segments exactly as the normalized cap rings.
 * @param pieces Spatial spans in original traversal order.
 * @param offsets Loop boundaries in the span list.
 * @param frame Common sketch frame.
 * @param travel Translation of the terminal cap.
 * @param offset Signed inward displacement at the terminal cap.
 * @param direction Original directed wire sweep axis.
 * @param distance Original requested distance.
 * @return Independently validated boundary or failure.
 */
Body Sweep(
    std::vector<Curve>&       pieces,
    std::span<const unsigned> offsets,
    const PlaneForm&          frame,
    Point                     travel,
    double                    offset,
    Point                     direction,
    double                    distance) {
    Region region;
    region.frame_ = frame;
    bool linear   = true;
    for (std::size_t l = 1; l < offsets.size(); ++l) {
        auto& ring = l == 1 ? region.outer_ : region.holes_.emplace_back();
        ring.reserve(offsets[l] - offsets[l - 1]);
        for (auto i = offsets[l - 1]; i < offsets[l]; ++i) {
            const auto p = Cartesian(pieces[i].Controls().front()) - frame.origin_;
            ring.emplace_back(glm::dot(p, frame.du_), glm::dot(p, frame.dv_));
            linear &= pieces[i].Controls().size() == 2;
        }
    }
    if (linear && offset == 0.) {
        const auto normal = glm::cross(frame.du_, frame.dv_);
        const auto height = glm::dot(normal, travel);
        if (std::isfinite(height) && height > 0. &&
            glm::length(glm::cross(normal, travel)) <=
                64. * std::numeric_limits<double>::epsilon() * glm::length(travel)) {
            return Detail::SweepOrder::Make(
                region, height / glm::length(normal), pieces, direction, distance);
        }
        return Extrude(region, travel);
    }
    Detail::Section section;
    if (Detail::PrepareLoops(region.outer_, region.holes_, frame, section) != BodyStatus::SUCCESS ||
        section.points_.size() != pieces.size()) {
        return {};
    }
    if (linear) {
        return Detail::LinearSweep(section, travel, offset, 0.);
    }
    std::vector<std::optional<Curve>> curves(pieces.size());
    for (std::size_t l = 1; l < offsets.size(); ++l) {
        const auto  start = offsets[l - 1], end = offsets[l];
        const auto& ring    = l == 1 ? region.outer_ : region.holes_[l - 2];
        const bool  reverse = section.points_[start + 1] != ring[1];
        for (auto i = start; i < end; ++i) {
            auto& source = pieces[reverse ? end - 1 - (i - start) : i];
            if (source.Controls().size() > 2) {
                if (reverse) {
                    curves[i] = source.ReversedChecked();
                    if (!curves[i]) {
                        return {};
                    }
                } else {
                    curves[i] = std::move(source);
                }
            }
        }
    }
    return Detail::LinearSweep(section, travel, offset, 0., curves);
}

/**
 * @brief Orients polygon loops toward the destination cap for either height sign.
 * @param section Normalized polygonal section.
 * @param travel World translation.
 */
void Orient(Detail::Section& section, Point travel) {
    if (glm::dot(section.normal_, travel) > 0.) {
        return;
    }
    section.normal_    = -section.normal_;
    section.frame_.dv_ = -section.frame_.dv_;
    for (auto& p : section.points_) {
        p.y = -p.y;
    }
    for (std::size_t l = 1; l < section.offsets_.size(); ++l) {
        std::reverse(
            section.points_.begin() + section.offsets_[l - 1] + 1,
            section.points_.begin() + section.offsets_[l]);
    }
}
}

/**
 * @brief Builds an oblique prism or delegates a normal translation to the editable prism path.
 * @param region Polygonal input.
 * @param translation Signed cap displacement.
 * @return Closed immutable prism on success.
 */
Body Extrude(const Region& region, const Point& translation) {
    const auto normal = glm::cross(region.frame_.du_, region.frame_.dv_);
    const auto height = glm::dot(normal, translation);
    const auto length = glm::length(translation);
    if (!(std::isfinite(length) && std::abs(height) > 1.e-12 * length)) {
        return {};
    }
    if (glm::length(glm::cross(normal, translation)) <=
        64. * std::numeric_limits<double>::epsilon() * length) {
        return Extrude(region, height / glm::length(normal));
    }
    Detail::Section section;
    if (Detail::PrepareLoops(region.outer_, region.holes_, region.frame_, section) !=
        BodyStatus::SUCCESS) {
        return {};
    }
    Orient(section, translation);
    return Detail::LinearSweep(section, translation, 0., 0.);
}

/**
 * @brief Sweeps line offsets with a fixed normal distance at each height.
 * @param region Planar input.
 * @param height Signed axial travel.
 * @param draft Inward slope angle.
 * @param foot Initial straight height.
 * @return Measured, oriented body or failure.
 */
Body TaperedExtrude(const Region& region, double height, double draft, double foot) {
    if (!(std::isfinite(height) && foot >= 0. && foot < std::abs(height) &&
          std::abs(draft) < kDraftLimit)) {
        return {};
    }
    if (draft == 0.) {
        return Extrude(region, height);
    }
    Detail::Section section;
    if (Detail::PrepareLoops(region.outer_, region.holes_, region.frame_, section) !=
        BodyStatus::SUCCESS) {
        return {};
    }
    const auto travel = height * section.normal_;
    Orient(section, travel);
    return Detail::LinearSweep(section, travel, (std::abs(height) - foot) * std::tan(draft), foot);
}

/**
 * @brief Normalizes directed sweep inputs and checks the full rational control polygons.
 * @param profile Spatial exterior and optional hole loops.
 * @param direction World direction.
 * @param distance Travel length.
 * @param draft Inward angle in radians.
 * @return Independently verified solid.
 */
Body Extrude(
    std::span<const Curve> profile,
    const Point&           direction,
    double                 distance,
    double                 draft) {
    const auto length = glm::length(direction);
    if (!(distance > 1.e-9 && distance < 1.e9 && length > 0. && std::isfinite(length) &&
          std::abs(draft) < kDraftLimit)) {
        return {};
    }
    const auto axis = direction / length;
    PlaneForm  frame;
    double     epsilon;
    if (!Detail::Placement(profile, axis, frame, epsilon)) {
        return {};
    }
    if (draft != 0. && glm::length(glm::cross(glm::cross(frame.du_, frame.dv_), axis)) > 1.e-12) {
        return {};
    }
    const auto         offset = distance * std::tan(draft);
    std::vector<Curve> aligned;
    if (auto round = RoundProfile(profile, axis, distance, offset, epsilon, aligned)) {
        return std::move(*round);
    }
    if (!aligned.empty()) {
        profile = aligned;
    }
    std::vector<Curve> pieces;
    pieces.reserve(profile.size());
    std::vector<unsigned> offsets;
    if (!Detail::Chains(profile, epsilon, pieces, offsets)) {
        return {};
    }
    return Sweep(pieces, offsets, frame, distance * axis, offset, direction, distance);
}

/**
 * @brief Uses a translation directly for an undrafted profile.
 * @param profile Ordered closed loops.
 * @param translation Displacement vector.
 * @return Validated body.
 */
Body Extrude(std::span<const Curve> profile, const Point& translation) {
    return Extrude(profile, translation, glm::length(translation));
}
}
