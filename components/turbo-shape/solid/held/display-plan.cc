/**
 * @file display-plan.cc
 * @brief Builds a complete immutable viewport plan from the checked solid.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#include "held-body.h"
#include "solid/tessellation/display-rules.h"
#include "solid/tessellation/planar-mesh.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
using Ring = std::vector<glm::dvec2>;

/**
 * @brief Reads each edge once in trim direction, omitting its endpoint at the next use.
 * @param shell Native boundary.
 * @param use Directed edge-use index.
 * @param stations Edge fractions in canonical order.
 * @param points Corresponding canonical world positions.
 * @param face Destination parameter and fixed-position arrays.
 * @return True if every trim evaluates on the original chart.
 */
bool AppendEdge(
    const Boundary&             shell,
    std::uint32_t               use,
    std::span<const double>     stations,
    std::span<const glm::dvec3> points,
    FacePlan&                   face) {
    const auto& edge    = shell.uses_[use];
    const bool  forward = shell.edges_[edge.edge_].x == use;
    for (std::size_t j = 0; j + 1 < points.size(); ++j) {
        const auto k  = forward ? j : points.size() - 1 - j;
        const auto uv = shell.TrimPoint(use, forward ? stations[k] : 1. - stations[k]);
        if (!uv || !std::isfinite(uv->x) || !std::isfinite(uv->y)) {
            return false;
        }
        face.uv_.push_back(*uv);
        face.fixed_.push_back(points[k]);
    }
    return true;
}

/**
 * @brief Resolves the face chart and chooses the matching native mesher.
 * @param body Checked source solid.
 * @param plan Shared surface handles and edge samples.
 * @param stations Spatial curve parameters by edge.
 * @param rules Display settings.
 * @param side Maximum side on this face.
 * @param face Destination in record order.
 * @return True only for complete, oriented, locally indexed triangles.
 */
bool PlanFace(
    const Body&                             body,
    const TessPlan&                         plan,
    const std::vector<std::vector<double>>& stations,
    const Detail::DisplayRules&             rules,
    double                                  side,
    FacePlan&                               face) {
    const auto& shell  = body.Shell();
    const auto& g      = shell.geometry_;
    const auto& s      = plan.surfaces_[face.surface_];
    const bool  planar = std::holds_alternative<PlaneForm>(*s.Form());
    const auto  loops  = body.FaceLoops(face.face_);
    if (loops.empty() || (!planar && loops.size() != 1)) {
        return false;
    }
    std::vector<Ring> rings;
    for (const auto& loop : loops) {
        const auto start = face.uv_.size();
        for (auto i = loop.first_; i < loop.first_ + loop.size_; ++i) {
            const auto edge = shell.uses_[i].edge_;
            if (!AppendEdge(shell, i, stations[edge], plan.edges_[edge], face)) {
                return false;
            }
        }
        if (planar) {
            rings.emplace_back(face.uv_.begin() + start, face.uv_.end());
        }
    }
    if (planar) {
        auto fill = TriangulatePlanar(rings);
        if (!fill || fill.points_ != face.uv_) {
            return false;
        }
        face.triangles_ = std::move(fill.triangles_);
    } else if (g && g->ball_) {
        if (!Detail::DisplayBall(s, rules, side, face)) {
            return false;
        }
    } else if (!s.ControlNet() || !Detail::DisplayGrid(s, rules, side, face)) {
        return false;
    }
    if (!planar && !Detail::RefineDisplay(s, rules.chord_, bool(g->ball_), face)) {
        return false;
    }
    if (face.flip_) {
        for (auto& t : face.triangles_) {
            std::swap(t.y, t.z);
        }
    }
    return !face.triangles_.empty();
}
}

/**
 * @brief Builds an all-or-nothing plan without exposing partial or open boundaries.
 * @param chord Model-space chord budget.
 * @param angle Optional angular threshold in radians.
 * @return Shared plan or an empty handle for the existing CPU fallback.
 */
std::shared_ptr<const TessPlan> HeldBody::DisplayPlan(double chord, std::optional<double> angle)
    const {
    if (!body_ || body_.Shell().faces_.empty()) {
        return {};
    }
    const auto& shell = body_.Shell();
    const auto  count = shell.faces_.size();
    if (count > UINT32_MAX) {
        return {};
    }
    Detail::DisplayRules rules{
        std::isfinite(chord) && chord > 0. ? chord : .05,
        angle && std::isfinite(*angle) && *angle > 0. ? std::max(*angle, std::numbers::pi / 180.)
                                                      : std::numeric_limits<double>::infinity(),
        0.};
    auto plan = std::make_shared<TessPlan>();
    plan->surfaces_.reserve(count);
    plan->faces_.resize(count);
    for (std::uint32_t f = 0; f < count; ++f) {
        const auto exact = body_.ExactFace(f);
        if (!exact || !exact->Parameters()) {
            return {};
        }
        plan->surfaces_.push_back(exact->Parameters());
        auto& face    = plan->faces_[f];
        face.face_    = f;
        face.surface_ = f;
        face.flip_    = shell.geometry_ && shell.geometry_->reversed_[f];
    }
    std::vector<std::vector<double>> stations;
    std::vector<double>              sizes;
    if (!Detail::DisplayEdges(body_, rules, *plan, stations, sizes)) {
        return {};
    }
    for (auto& face : plan->faces_) {
        if (!PlanFace(body_, *plan, stations, rules, sizes[face.face_], face)) {
            return {};
        }
    }
    if (!Detail::CheckDisplay(*plan, rules.chord_)) {
        return {};
    }
    return plan;
}

}
