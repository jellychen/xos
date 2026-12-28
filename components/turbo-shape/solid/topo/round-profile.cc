/**
 * @file round-profile.cc
 * @brief Checks full-turn extent and orientation of exact round walls.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "round-profile.h"
#include "periodic-turn.h"

#include <cmath>
#include <glm/geometric.hpp>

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

/**
 * @brief Recognizes the deck, exterior wall, deck and optional bore of a periodic sweep.
 * @details Only the verified complete-turn builder may generate a circular loop with a
 * single vertex. Reject traced chamfers, skew or incomplete walls and other meridians.
 * @param body Retained solid owning all borrowed analytic supports.
 * @return Matched concentric cylinders or no value for a different support arrangement.
 */
std::optional<RoundProfile> ReadCompleteRoundProfile(const Body& body) noexcept {
    const auto& shell = body.Shell();
    const auto& g     = shell.geometry_;
    if (!g || !g->turn_) {
        return ReadRoundProfile(body);
    }
    const bool bore = shell.faces_.size() == 4;
    if ((!bore && shell.faces_.size() != 3) || !g->turn_->Charts() ||
        shell.vertices_.size() != (bore ? 4u : 2u) || shell.edges_.size() != (bore ? 6u : 3u)) {
        return {};
    }
    const auto axis = [&](std::size_t f) -> const AxialForm* {
        const auto& patch = g->surfaces_[f];
        const auto* a     = patch.CylinderSupport();
        if (!a || !(a->height_ > 0. && a->radius_ > 0.) || !patch.ControlNet() ||
            bool(g->reversed_[f]) != (f == 3) || patch.Domain().range_[0] != glm::dvec2(0., 4.) ||
            patch.Domain().range_[1] != glm::dvec2(0., a->height_)) {
            return nullptr;
        }
        return a;
    };
    const auto* outer = axis(1);
    const auto* inner = bore ? axis(3) : nullptr;
    if (!outer || (bore && (!inner || !(inner->radius_ < outer->radius_) ||
                            inner->origin_ != outer->origin_ || inner->z_ != outer->z_ ||
                            inner->x_ != outer->x_ || inner->height_ != outer->height_))) {
        return {};
    }
    for (std::size_t f : {0u, 2u}) {
        const auto* cap = std::get_if<PlaneForm>(g->surfaces_[f].Form());
        if (!cap || bool(g->reversed_[f]) != (f == 0) ||
            shell.faces_[f].size_ != (bore ? 2u : 1u)) {
            return {};
        }
        const auto center = outer->origin_ + (f ? outer->height_ : 0.) * outer->z_;
        const auto normal = glm::cross(cap->du_, cap->dv_);
        if (glm::length(normal - outer->z_) > 1.e-12 ||
            std::abs(glm::dot(center - cap->origin_, outer->z_)) > g->gap_) {
            return {};
        }
    }
    return RoundProfile{outer, inner};
}

/**
 * @brief Reads a meridian corner from either complete-turn incidence layout.
 * @param body Recognized linear full turn.
 * @param edge Physical edge or parameter seam.
 * @return Corner index in meridian order or four on failure.
 */
unsigned RoundRim(const Body& body, std::size_t edge) noexcept {
    const auto faces = body.EdgeFaces(edge);
    if (!faces || faces->x == faces->y) {
        return 4;
    }
    const auto  low = std::min(faces->x, faces->y), high = std::max(faces->x, faces->y);
    const auto& g = body.Shell().geometry_;
    if (g && g->turn_) {
        if (high == 3 && (low == 0 || low == 2)) {
            return low == 0 ? 0 : 3;
        }
        return (low == 0 && high == 1) ? 1 : (low == 1 && high == 2) ? 2 : 4;
    }
    if (low > 1 || high < 2) {
        return 4;
    }
    return high < 4 ? 1 + low : 3 * low;
}
}
