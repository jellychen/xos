/**
 * @file round-profile.cc
 * @brief Checks full-turn extent and orientation of exact round walls.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "round-profile.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Checks the complete linear wall parameter ranges and their shared axis.
 * @param body Input solid that must outlive the returned profile.
 * @return Borrowed support records or no match.
 */
std::optional<RoundProfile> ReadRoundProfile(const Body& body) noexcept {
    const auto& geometry = body.Shell().geometry_;
    if (!geometry) {
        return std::nullopt;
    }

    /*
     * Require two complete half-turn charts per wall and two planar caps.
     * Partial turns, sloping end cuts and trimmed analytic walls need general intersection.
     */
    const auto& surfaces = geometry->surfaces_;
    const bool  hollow   = surfaces.size() == 6;
    if ((!hollow && surfaces.size() != 4) || !std::get_if<PlaneForm>(surfaces[0].Form()) ||
        !std::get_if<PlaneForm>(surfaces[1].Form())) {
        return std::nullopt;
    }
    const auto* outer = surfaces[2].LinearSupport();
    const auto* inner = hollow ? surfaces[4].CylinderSupport() : nullptr;
    if (!outer || (hollow && (!inner || outer->radius_ != outer->end_radius_))) {
        return std::nullopt;
    }
    for (std::size_t i = 2; i < surfaces.size(); ++i) {
        const auto&  surface = surfaces[i];
        const auto*  axis    = surface.LinearSupport();
        const auto*  ref     = i < 4 ? outer : inner;
        const auto&  ranges  = surface.Domain().range_;
        const double start   = i % 2 ? 2. : 0.;
        if (!axis || !std::get_if<Tensor>(surface.Form()) ||
            bool(geometry->reversed_[i]) != (i >= 4) || axis->origin_ != outer->origin_ ||
            axis->x_ != outer->x_ || axis->z_ != outer->z_ || axis->height_ != outer->height_ ||
            axis->radius_ != ref->radius_ || axis->end_radius_ != ref->end_radius_ ||
            ranges[0] != glm::dvec2(start, start + 2.) ||
            ranges[1] != glm::dvec2(0., outer->height_)) {
            return std::nullopt;
        }
    }

    return RoundProfile{outer, inner};
}

}
