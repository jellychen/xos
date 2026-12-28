/**
 * @file support.cc
 * @brief Exposes retained face supports and edge tolerances without building a query index.
 * @details Adapted from SolidCraft kernel-api and SolidCore prism queries. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "ball-form.h"
#include "body.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Follows SolidCore form_turns independently of the shell's face orientation.
 * @return Sign of the chart reversal or no value for an unresolved normal.
 */
std::optional<bool> FaceExact::FormTurns() const noexcept {
    if (!form_) {
        return false;
    }
    const auto* label = std::get_if<AxialForm>(&surface_);
    const auto& range = form_.Domain().range_;
    if (!label || !range[0] || !range[1]) {
        return {};
    }
    const auto jet =
        form_.Jet(.5 * (range[0]->x + range[0]->y), .5 * (range[1]->x + range[1]->y), 1);
    if (!jet) {
        return {};
    }
    const auto d       = jet->point_ - label->origin_;
    auto       outward = d;
    if (label->kind_ != AxialKind::SPHERE) {
        const auto   z      = label->z_;
        const double square = glm::dot(z, z);
        if (!(square > 0.)) {
            return {};
        }
        outward -= z * (glm::dot(d, z) / square);
        if (label->kind_ == AxialKind::TORUS) {
            const double length = glm::length(outward);
            if (!(length > 1.e-9)) {
                return {};
            }
            outward = jet->point_ - (label->origin_ + (outward / length) * label->radius_);
        }
    }
    const double along = glm::dot(glm::cross(jet->du_, jet->dv_), outward);
    if (!std::isfinite(along) || along == 0.) {
        return {};
    }
    return along < 0.;
}

/**
 * @brief Separates a labelled wall from its retained rational UV chart.
 * @param face Snapshot-local face index.
 * @return Original support and optional parameter form or no value for an unknown face.
 */
std::optional<FaceExact> Body::ExactFace(std::size_t face) const {
    const auto& shell = Shell();
    if (face >= shell.faces_.size()) {
        return {};
    }
    if (!shell.geometry_) {
        return FaceExact{Surface::Plane(shell.faces_[face].plane_), {}};
    }
    const auto& surface = shell.geometry_->surfaces_[face];
    if (shell.geometry_->ball_) {
        if (const auto sphere = shell.geometry_->ball_->Support()) {
            return FaceExact{*sphere, surface};
        }
    }
    if (surface.ControlNet()) {
        if (const auto* wall = surface.LinearSupport()) {
            return FaceExact{*wall, surface};
        }
    }
    return FaceExact{surface, {}};
}

/**
 * @brief Reads the same per-edge limit as boundary inspection.
 * @param edge Snapshot-local edge index.
 * @return Maximum permitted gap in model units or no value outside the snapshot.
 */
std::optional<double> Body::EdgeTolerance(std::size_t edge) const noexcept {
    const auto& shell = Shell();
    if (edge >= shell.edges_.size()) {
        return {};
    }
    if (placement_zone_ > 0.) {
        return placement_zone_;
    }
    if (shell.seams_) {
        return shell.seams_->EdgeZone(shell.edges_[edge]);
    }
    return shell.geometry_ ? shell.geometry_->tolerances_[edge] : 1.e-7;
}

/**
 * @brief Computes the planar projection tolerance from the diagonal of all edge endpoints.
 * @return Model-space distance, absent for a missing or nonfinite size.
 */
std::optional<double> Body::PlanarEdgesTolerance() const noexcept {
    const auto& shell = Shell();
    if (shell.edges_.empty()) {
        return {};
    }

    /*
     * A validated closed body has no isolated vertices. Scanning its contiguous
     * vertex array visits exactly the endpoint set of SolidCore body_size once.
     * Curve extrema must not contribute to this particular size measure.
     */
    auto lo = shell.vertices_.front(), hi = lo;
    for (const auto& p : shell.vertices_) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const auto diagonal = glm::length(hi - lo);
    if (!std::isfinite(diagonal)) {
        return {};
    }
    return std::max(std::max(1., diagonal) * 1.e-7, 1.e-9) * 10.;
}

}
