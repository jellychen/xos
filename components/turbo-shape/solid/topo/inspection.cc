/**
 * @file inspection.cc
 * @brief Checks exact body incidence, spatial trim agreement and shell validity.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-shell.h"
#include "wall-trim.h"
#include "solid/surface/trim-gap.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Evaluates edge-curve agreement at both ends and the midpoint as in SolidCore.
 * @param shell Topologically valid source boundary.
 * @param index Directed edge use on one surface.
 * @param report Receives the largest measured residual and the first use attaining it.
 * @param tolerance Allowed error for this spatial edge.
 * @param within Set to false for a failed sample or insufficient rail tolerance.
 * @return False when a sample cannot be evaluated.
 */
bool Agreement(
    const Boundary& shell,
    std::uint32_t   index,
    Inspection&     report,
    double          tolerance,
    bool&           within) noexcept {
    const auto& use   = shell.uses_[index];
    const auto& next  = shell.uses_[use.next_];
    const auto  face  = shell.loops_[use.loop_].face_;
    const auto& plane = shell.faces_[face].plane_;
    const auto& a     = shell.vertices_[use.vertex_];
    const auto& b     = shell.vertices_[next.vertex_];
    // The three reporting stations can miss an interior peak. A tighter
    // request must still cover the entire fitted rail.
    if (const auto& g = shell.geometry_;
        g && !g->bands_.empty() && g->maps_[index].gap_ > tolerance) {
        const auto* band = g->Band(face);
        const auto  side = g->sides_[index];
        if (band && side >= 2 && side < 4) {
            const auto& fit   = band->rails_[side - 2];
            const auto& curve = g->curves_[use.edge_];
            if (!fit || !curve) {
                return false;
            }
            within =
                within && BoundTrimGap(g->surfaces_[face], *curve, *fit, tolerance).has_value();
        } else if (
            band || (side == Detail::kProfileArc && g->curves_[use.edge_] &&
                     g->curves_[use.edge_]->Space().Degree() == 3)) {
            within = false;
        }
    }
    for (unsigned sample = 0; sample < 3; ++sample) {
        double gap;
        if (shell.geometry_) {
            const double fraction = .5 * sample;
            const auto   edge     = shell.EdgePoint(
                use.edge_, shell.edges_[use.edge_].x == index ? fraction : 1. - fraction);
            const auto uv = shell.TrimPoint(index, fraction);
            if (!edge || !uv) {
                return false;
            }
            const auto point = shell.FacePoint(shell.loops_[use.loop_].face_, *uv);
            if (!point) {
                return false;
            }
            gap = glm::length(*point - *edge);
        } else {
            const auto uv   = sample == 0   ? use.uv_
                              : sample == 2 ? next.uv_
                                            : (use.uv_ + next.uv_) * .5;
            const auto line = sample == 0 ? a : sample == 2 ? b : (a + b) * .5;
            gap = glm::length(plane.origin_ + uv.x * plane.du_ + uv.y * plane.dv_ - line);
        }
        within = within && gap <= tolerance;
        if (!std::isfinite(gap)) {
            return false;
        }
        if (!report.worst_use_ || gap > report.largest_gap_) {
            report.largest_gap_ = gap;
            report.worst_use_   = index;
            report.fraction_    = .5 * sample;
        }
    }
    return true;
}

/**
 * @brief Builds a new shell from the original oriented loops without using cached results.
 * @param shell Boundary after topology and geometry checks.
 * @return True for a complete positive-volume, separated planar shell.
 */
bool Recheck(const Boundary& shell) {
    std::vector<PlanarFace> faces;
    faces.reserve(shell.faces_.size());
    for (const auto& face : shell.faces_) {
        auto& input  = faces.emplace_back();
        input.plane_ = face.plane_;
        input.holes_.reserve(face.size_ - 1);
        for (unsigned i = 0; i < face.size_; ++i) {
            const auto& loop = shell.loops_[face.first_ + i];
            auto&       ring = i ? input.holes_.emplace_back() : input.outer_;
            ring.reserve(loop.size_);
            for (unsigned j = 0; j < loop.size_; ++j) {
                ring.push_back(shell.uses_[loop.first_ + j].vertex_);
            }
        }
    }
    return bool(Body::FromFaces(shell.vertices_, faces));
}
}

/**
 * @brief Runs topology checks before following any edge, face or loop reference.
 * @param level Requested depth.
 * @param shortEdge Report positive edges shorter than this length.
 * @param tolerance Maximum permitted spatial trim gap.
 * @return Independent inspection results without any changes to the source.
 */
Inspection Boundary::Check(CheckLevel level, double shortEdge, std::optional<double> tolerance)
    const {
    Inspection report;
    if (!(std::isfinite(shortEdge) && shortEdge >= 0. &&
          (!tolerance || (std::isfinite(*tolerance) && *tolerance >= 0.))) ||
        (level != CheckLevel::BASIC && level != CheckLevel::GEOMETRY && level != CheckLevel::ALL)) {
        return report;
    }
    report.status_ = CheckStatus::TOPOLOGY;
    if (!IsClosedManifold()) {
        return report;
    }
    if (level != CheckLevel::BASIC) {
        report.status_ = CheckStatus::GEOMETRY;
        if (geometry_ &&
            (geometry_->surfaces_.size() != faces_.size() ||
             geometry_->reversed_.size() != faces_.size() ||
             geometry_->tolerances_.size() != edges_.size() ||
             geometry_->curves_.size() != edges_.size() ||
             geometry_->maps_.size() != uses_.size() || geometry_->sides_.size() != uses_.size() ||
             geometry_->transverse_.size() != uses_.size())) {
            return report;
        }
        for (unsigned i = 0; i < faces_.size(); ++i) {
            const auto& face = faces_[i];
            if (geometry_ && !std::get_if<PlaneForm>(geometry_->surfaces_[i].Form())) {
                continue;
            }
            const auto&  plane = face.plane_;
            const double area  = glm::length(glm::cross(plane.du_, plane.dv_));
            if (!(std::isfinite(area) && area > 0.)) {
                return report;
            }
        }
        for (std::uint32_t i = 0; i < edges_.size(); ++i) {
            const auto edge = edges_[i];
            const auto length =
                geometry_ && geometry_->curves_[i]
                    ? Detail::CurveLength(*geometry_->curves_[i])
                    : glm::length(
                          vertices_[uses_[edge.x].vertex_] - vertices_[uses_[edge.y].vertex_]);
            if (!(std::isfinite(length) && length > 0.)) {
                return report;
            }
            if (!report.shortest_edge_ || length < report.minimum_length_) {
                report.shortest_edge_  = i;
                report.minimum_length_ = length;
            }
            if (length < shortEdge) {
                report.short_edges_.push_back(i);
            }
        }
        bool within = true;
        for (std::uint32_t i = 0; i < uses_.size(); ++i) {
            const auto limit =
                tolerance.value_or(geometry_ ? geometry_->tolerances_[uses_[i].edge_] : 1e-7);
            if (!(std::isfinite(limit) && limit >= 0.) ||
                !Agreement(*this, i, report, limit, within)) {
                return report;
            }
        }
        if (!within) {
            report.status_ = CheckStatus::GAP;
            return report;
        }
        if (level == CheckLevel::ALL &&
            !(geometry_ ? Detail::RecheckPatches(*this) : Recheck(*this))) {
            report.status_ = CheckStatus::INVALID_SHELL;
            return report;
        }
    }
    report.status_ = CheckStatus::SUCCESS;
    return report;
}

}
