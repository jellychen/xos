/**
 * @file inspection.cc
 * @brief Checks exact body incidence, spatial trim agreement and shell validity.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-shell.h"
#include "periodic-turn.h"
#include "wall-trim.h"
#include "solid/surface/trim-gap.h"

#include <algorithm>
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
    if (const auto& g = shell.geometry_; g && g->turn_ && !g->turn_->Trims().empty()) {
        within = within && g->maps_[index].gap_ <= tolerance;
    }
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
        if (shell.seams_ && !shell.seams_->Corners().empty()) {
            const auto&  seams = *shell.seams_;
            const double f     = .5 * sample;
            const auto   edge =
                shell.EdgePoint(use.edge_, shell.edges_[use.edge_].x == index ? f : 1. - f);
            const auto uv = shell.TrimPoint(index, f);
            if (!edge || !uv) {
                return false;
            }
            const auto surface = shell.FacePoint(face, *uv);
            if (!surface) {
                return false;
            }
            const auto welded = (1. - f) * a + f * b;
            gap               = std::max(
                {glm::distance(*surface, *edge),
                               glm::distance(welded, *edge),
                               glm::distance(welded, *surface)});
            const auto   radii  = seams.Radii();
            const double radius = std::lerp(radii[use.vertex_], radii[next.vertex_], f);
            within              = within && gap <= radius;
        } else if (shell.geometry_) {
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
 * @brief Recovers directed planar loops without using cached triangulation.
 * @param shell Boundary after topology and geometry checks.
 * @return Oriented face records in boundary order.
 */
std::vector<PlanarFace> RecheckFaces(const Boundary& shell) {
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
    return faces;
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
    return Inspect(level, shortEdge, tolerance, nullptr);
}

/**
 * @brief Validates a boundary and optionally captures the same reconstruction.
 * @param level Requested inspection depth.
 * @param shortEdge Advisory length threshold.
 * @param tolerance Optional trim agreement limit.
 * @param rebuilt Optional full reconstruction destination, untouched on failure.
 * @return Inspection with indices in this boundary.
 */
Inspection Boundary::Inspect(
    CheckLevel            level,
    double                shortEdge,
    std::optional<double> tolerance,
    Body*                 rebuilt) const {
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
        if (seams_ && !seams_->Corners().empty()) {
            if (seams_->Corners().size() != uses_.size()) {
                return report;
            }
            std::vector<unsigned char> anchored(vertices_.size());
            for (std::size_t i = 0; i < uses_.size(); ++i) {
                const auto vertex = uses_[i].vertex_;
                if (vertices_[vertex] == seams_->Corners()[i]) {
                    anchored[vertex] = 1;
                }
            }
            if (std::ranges::find(anchored, 0) != anchored.end()) {
                return report;
            }
        }
        if (seams_ && !seams_->Matches(*this)) {
            return report;
        }
        if (geometry_ &&
            (geometry_->surfaces_.size() != faces_.size() ||
             geometry_->reversed_.size() != faces_.size() ||
             geometry_->tolerances_.size() != edges_.size() ||
             geometry_->curves_.size() != edges_.size() ||
             geometry_->maps_.size() != uses_.size() || geometry_->sides_.size() != uses_.size() ||
             geometry_->transverse_.size() != uses_.size())) {
            return report;
        }
        if (geometry_) {
            const auto& g = *geometry_;
            if ((!g.bands_.empty() && g.bands_.size() != faces_.size()) ||
                !(std::isfinite(g.uncertainty_) && g.uncertainty_ >= 0.)) {
                return report;
            }
            for (const auto& surface : g.surfaces_) {
                if (!surface) {
                    return report;
                }
            }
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
            const auto limit = tolerance.value_or(
                geometry_ ? geometry_->tolerances_[uses_[i].edge_]
                : seams_ && !seams_->Corners().empty()
                    ? std::max(
                          seams_->Radii()[uses_[i].vertex_],
                          seams_->Radii()[uses_[uses_[i].next_].vertex_])
                    : 1e-7);
            if (!(std::isfinite(limit) && limit >= 0.) ||
                !Agreement(*this, i, report, limit, within)) {
                return report;
            }
        }
        if (!within) {
            report.status_ = CheckStatus::GAP;
            return report;
        }
        if (level == CheckLevel::ALL) {
            report.status_ = CheckStatus::INVALID_SHELL;
            if (geometry_) {
                if (!Detail::RecheckPatches(*this, rebuilt)) {
                    return report;
                }
            } else {
                auto candidate = Body::BuildFaces(vertices_, RecheckFaces(*this), {}, seams_);
                if (!candidate) {
                    return report;
                }
                if (rebuilt) {
                    *rebuilt = std::move(candidate);
                }
            }
        }
    }
    report.status_ = CheckStatus::SUCCESS;
    return report;
}

}
