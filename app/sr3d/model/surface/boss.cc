/** @file boss.cc
 * @brief Drill a circular boss when the general solid boolean rejects nested cylinder walls.
 */
#include "exact.h"
#include <numbers>
#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {
using Index = uint32_t;

/** @brief Classify each complete loop against a disk. Reject any partial crossing. */
std::optional<bool>
Covers(const CAD::Body& body, Index id, const SketchPlane& frame, double radius) {
    const auto& shell  = body.Shell();
    bool        inside = false;
    for (const auto& loop : body.FaceLoops(id)) {
        if (loop.size_ == 2) {
            // Only accept a circular rim made from two exact coaxial half walls.
            std::optional<bool> encloses;
            for (Index i = 0; i < 2; ++i) {
                const auto& side = shell.uses_[loop.first_ + i];
                const auto  wall = shell.loops_[shell.uses_[side.twin_].loop_].face_;
                auto        axis = body.ExactCylinderFace(wall);
                if (!axis || !shell.geometry_->curves_[side.edge_] ||
                    glm::length(glm::cross(axis->axis_, frame.normal_)) > 1.e-10) {
                    return {};
                }
                double     distance = glm::length(frame.Local(axis->axis_point_));
                const bool contains = distance + radius < axis->radius_;
                if ((!contains && distance <= radius + axis->radius_) ||
                    (encloses && *encloses != contains)) {
                    return {};
                }
                encloses = contains;
            }
            if (*encloses) {
                inside = !inside;
            }
            continue;
        }
        for (Index i = 0; i < loop.size_; ++i) {
            const auto& edge = shell.uses_[loop.first_ + i];
            if (shell.geometry_->curves_[edge.edge_]) {
                return {};
            }
            const auto a = frame.Local(shell.vertices_[edge.vertex_]);
            const auto b = frame.Local(shell.vertices_[shell.uses_[edge.next_].vertex_]);
            auto       d = b - a;
            double     t =
                glm::dot(d, d) > 0. ? glm::clamp(-glm::dot(a, d) / glm::dot(d, d), 0., 1.) : 0.;
            if (glm::length(a + d * t) <= radius) {
                return {};
            }
            if ((a.y > 0) != (b.y > 0) && (a.x * b.y - b.x * a.y > 0) == (b.y > a.y)) {
                inside = !inside;
            }
        }
    }
    return inside;
}
}

CAD::Body DrillBoss(const CAD::Body& body, Index cap, SketchPlane frame, double radius) {
    const auto& shell = body.Shell();
    const auto& g     = shell.geometry_;
    if (!g || cap >= shell.faces_.size() ||
        !std::get_if<CAD::PlaneForm>(g->surfaces_[cap].Form())) {
        return {};
    }
    const double         gap = std::max(1.e-7, g->uncertainty_);
    std::optional<Index> exit;
    double               depth = 0;
    for (Index i = 0; i < shell.faces_.size(); ++i) {
        if (!std::get_if<CAD::PlaneForm>(g->surfaces_[i].Form())) {
            auto wall = body.ExactCylinderFace(i);
            if (!wall || glm::length(glm::cross(wall->axis_, frame.normal_)) > 1.e-10) {
                return {};
            }
            // The entire drill must miss every existing cylindrical wall, inside or outside.
            if (std::abs(glm::length(frame.Local(wall->axis_point_)) - wall->radius_) <=
                radius + gap) {
                return {};
            }
            continue;
        }
        const auto& plane  = shell.faces_[i].plane_;
        auto        normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
        auto        hit    = Covers(body, i, frame, radius + gap);
        if (!hit || (i == cap && !*hit)) {
            return {};
        }
        if (!*hit || i == cap) {
            continue;
        }
        if (exit || glm::length(normal + frame.normal_) > 1.e-10) {
            return {};
        }
        depth = glm::dot(frame.origin_ - plane.origin_, frame.normal_);
        exit  = i;
    }
    if (!exit || depth <= gap) {
        return {};
    }
    // Retain each original trim and its shared curve identity.
    auto                          points = shell.vertices_;
    std::vector<CAD::CurveEdge>   curves;
    std::vector<CAD::TrimmedFace> faces;
    for (Index i = 0; i < shell.faces_.size(); ++i) {
        auto& face        = faces.emplace_back();
        face.surface_     = g->surfaces_[i];
        face.reversed_    = g->reversed_[i];
        face.uncertainty_ = g->uncertainty_;
        for (const auto& loop : body.FaceLoops(i)) {
            auto& ring = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
            for (Index k = 0; k < loop.size_; ++k) {
                const auto& use = shell.uses_[loop.first_ + k];
                ring.push_back(use.vertex_);
                face.edge_ids_.push_back(1 + use.edge_);
            }
        }
    }
    for (Index i = 0; i < shell.edges_.size(); ++i) {
        if (auto& curve = g->curves_[i]) {
            auto pair = shell.edges_[i];
            curves.push_back({
                {shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_},
                *curve, i + 1
            });
        }
    }
    // Join two reversed half cylinders directly to the inlet and outlet.
    const CAD::PlaneForm base{frame.origin_ - depth * frame.normal_, frame.u_, frame.v_};
    const Index          v = points.size(), e = shell.edges_.size() + 1;
    for (Index side = 0; side < 2; ++side) {
        auto center = side ? frame.origin_ : base.origin_;
        points.push_back(center + frame.u_ * radius);
        points.push_back(center - frame.u_ * radius);
        auto&       face = faces[side ? cap : *exit];
        const Index a    = v + 2 * side;
        face.holes_.push_back({a + side, a + 1 - side});
        face.edge_ids_.insert(face.edge_ids_.end(), {e + 2 * side, e + 2 * side + 1});
    }
    for (Index half = 0; half < 2; ++half) {
        auto wall =
            CAD::Surface::CylinderPatch(base, radius, {2. * half, 2. * half + 2.}, {0., depth});
        if (!wall) {
            return {};
        }
        const Index a = v + half, b = v + 1 - half;
        faces.push_back({
            wall,
            true,
            {a, a + 2, b + 2, b},
            {},
            {e + 4 + half, e + 2 + half, e + 5 - half, e + half}
        });
        for (Index side = 0; side < 2; ++side) {
            auto rim = wall.IsoCurveChecked(1, side * depth);
            if (!rim) {
                return {};
            }
            curves.push_back({
                {a + 2 * side, b + 2 * side},
                *rim, e + 2 * side + half
            });
        }
    }
    auto   result   = CAD::Body::FromPatches(points, faces, curves);
    double expected = body.Volume() - std::numbers::pi * radius * radius * depth;
    if (!result || !result.Check() || std::abs(result.Volume() - expected) > 1.e-9 * expected) {
        return {};
    }
    return result;
}
}
