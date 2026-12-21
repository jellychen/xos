/**
 * @file sweep-profile.cc
 * @brief Checks actual cap curves shared by affine and helical sweep audits.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "sweep-profile.h"

#include "solid/construct/extrude.h"
#include "solid/construct/section.h"

#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Read each cap loop backwards to recover the oriented profile of the wall strip.
 * @param shell Sewn candidate.
 * @param inlet Initial planar face.
 * @param plane Oriented frame for the section at the inlet.
 * @param degree Expected longitudinal degree.
 * @param rails Receives the starting edge and profile curve of every strip.
 * @param epsilon Minimum resolvable length.
 * @return True for a simple planar section with consistent inner rings.
 */
bool ReadSweepProfile(
    const Boundary&         shell,
    unsigned                inlet,
    const PlaneForm&        plane,
    unsigned                degree,
    std::vector<SweepRail>& rails,
    double                  epsilon) {
    const auto& g   = *shell.geometry_;
    const auto& cap = shell.faces_[inlet];
    Region      section;
    section.frame_ = plane;
    bool curved    = false;
    for (unsigned l = 0; l < cap.size_; ++l) {
        const auto& loop = shell.loops_[cap.first_ + l];
        auto&       ring = l ? section.holes_.emplace_back() : section.outer_;
        const auto  base = unsigned(rails.size());
        for (unsigned j = 0; j < loop.size_; ++j) {
            const auto  edge = shell.uses_[loop.first_ + loop.size_ - 1 - j].twin_;
            const auto  face = shell.loops_[shell.uses_[edge].loop_].face_;
            const auto* net  = std::get_if<Tensor>(g.surfaces_[face].Form());
            if (!net || net->basis_[1].Degree() != degree || g.sides_[edge] != 0) {
                return false;
            }
            auto curve = g.surfaces_[face].IsoCurveChecked(1, net->basis_[1].Range().x);
            if (!curve) {
                return false;
            }
            curved |= curve->Controls().size() > 2;
            const auto p = (glm::dvec3(curve->Controls().front()) / curve->Controls().front().w) -
                           plane.origin_;
            ring.emplace_back(glm::dot(p, plane.du_), glm::dot(p, plane.dv_));
            rails.push_back({edge, base + (j + 1) % loop.size_, std::move(*curve)});
        }
    }
    Section checked;
    if (PrepareSection(section, checked) != BodyStatus::SUCCESS ||
        checked.points_.size() != rails.size() || !(checked.clearance_ > epsilon)) {
        return false;
    }
    for (unsigned i = 0; i < rails.size(); ++i) {
        const auto p = (glm::dvec3(rails[i].curve_.Controls().front()) /
                        rails[i].curve_.Controls().front().w) -
                       plane.origin_;
        if (glm::distance(
                checked.points_[i], glm::dvec2(glm::dot(p, plane.du_), glm::dot(p, plane.dv_))) >
            epsilon) {
            return false;
        }
    }

    /*
     * Chords alone cannot certify rational generators. A perpendicular
     * extrusion supplies an independent check of the actual loop curves.
     * Its walls have linear travel, so they cannot enter these higher-degree tests.
     */
    if (curved) {
        std::vector<Curve> curves;
        curves.reserve(rails.size());
        for (const auto& r : rails) {
            curves.push_back(r.curve_);
        }
        return bool(Extrude(curves, glm::cross(plane.du_, plane.dv_)));
    }
    return true;
}

}
