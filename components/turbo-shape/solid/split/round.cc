/**
 * @file round.cc
 * @brief Preserves rational rims and concentric bores at axial cuts.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "round.h"
#include "plane-cut.h"
#include "solid/topo/round-profile.h"

#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Interpolates the radius law of a full rational cylinder or frustum.
 * @param body Original closed shell.
 * @param tool Infinite plane perpendicular to the axis.
 * @return Independent lower and upper solids ordered by the tool normal, or no cut.
 */
std::optional<BodyParts> SplitRound(const Body& body, const PlaneForm& tool) {
    const auto profile = ReadRoundProfile(body);
    const auto frame   = CutFrame(tool);
    if (!frame || !profile) {
        return std::nullopt;
    }
    const auto [outer, inner] = *profile;
    const bool hollow         = inner != nullptr;

    /*
     * A near-axial plane is accepted only at arithmetic roundoff.
     */
    const auto   normal = glm::cross(frame->du_, frame->dv_);
    const double tilt   = glm::length(glm::cross(normal, outer->z_));
    if (!(tilt <= 32. * std::numeric_limits<double>::epsilon())) {
        return std::nullopt;
    }
    const double height =
        glm::dot(frame->origin_ - outer->origin_, normal) / glm::dot(normal, outer->z_);
    if (!(height > 0. && height < outer->height_)) {
        return std::nullopt;
    }
    const double radius = std::lerp(outer->radius_, outer->end_radius_, height / outer->height_);
    const double rest   = outer->height_ - height;
    PlaneForm    base{outer->origin_, outer->x_, glm::cross(outer->z_, outer->x_)};
    auto         lower = hollow ? Tube(radius, inner->radius_, height, base)
                                : Frustum(outer->radius_, radius, height, base);
    base.origin_ += height * outer->z_;
    auto upper = hollow ? Tube(radius, inner->radius_, rest, base)
                        : Frustum(radius, outer->end_radius_, rest, base);
    if (!lower || !upper) {
        return std::nullopt;
    }
    if (glm::dot(normal, outer->z_) < 0.) {
        std::swap(lower, upper);
    }
    return BodyParts{{lower}, {upper}};
}

}
