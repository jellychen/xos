/**
 * @file sections.cc
 * @brief Slices polygon shells on their exact supports without sampling or triangulating faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "sections.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Reuses a point common to two or more independently projected supports.
 * @param points Shared candidate vertices.
 * @param p Newly reconstructed position.
 * @param epsilon World-space roundoff bound.
 * @return A dense global index.
 */
[[nodiscard]] unsigned Vertex(std::vector<Point>& points, const Point& p, double epsilon) {
    for (unsigned i = 0; i < points.size(); ++i) {
        const auto d = points[i] - p;
        if (glm::dot(d, d) <= epsilon * epsilon) {
            return i;
        }
    }
    points.push_back(p);
    return unsigned(points.size() - 1);
}
}

/**
 * @brief Builds the two limiting polygons without offsetting the plane.
 * @param body Oriented closed solid with straight edges.
 * @param mask Back-side membership bit of this operand.
 * @return False on indeterminate normals or open intervals.
 */
bool Sections::Slice(const Body& body, unsigned mask) {
    const auto& shell = body.Shell();
    distances_.clear();
    distances_.reserve(shell.vertices_.size());
    for (const auto& p : shell.vertices_) {
        const auto distance = glm::dot(p - plane_.origin_, normal_);
        distances_.push_back(std::abs(distance) <= epsilon_ ? 0. : distance);
    }

    /*
     * Both incident faces must see the very same node. Edges on the plane
     * are handled by their adjacent endpoints in each one-sided limit.
     */
    constexpr auto kUnset = std::numeric_limits<unsigned>::max();
    nodes_.assign(shell.edges_.size(), kUnset);
    for (std::size_t i = 0; i < shell.faces_.size(); ++i) {
        const auto& face    = shell.faces_[i].plane_;
        const auto  tangent = glm::cross(normal_, glm::normalize(glm::cross(face.du_, face.dv_)));
        events_.clear();
        for (const auto& use : body.FaceEdges(i)) {
            const auto a = use.vertex_, b = shell.uses_[use.next_].vertex_;
            const auto x = distances_[a], y = distances_[b];
            const auto sides =
                ((x < 0.) != (y < 0.) ? mask : 0u) | ((x > 0.) != (y > 0.) ? mask << 1 : 0u);
            if (!sides) {
                continue;
            }
            auto& node = nodes_[use.edge_];
            if (node == kUnset) {
                const auto& p     = shell.vertices_[a];
                const auto& q     = shell.vertices_[b];
                const Point hit   = std::abs(x) <= std::abs(y) ? p + (q - p) * (x / (x - y))
                                                               : q + (p - q) * (y / (y - x));
                const auto  delta = hit - plane_.origin_;
                node = overlay_.Node({glm::dot(delta, plane_.du_), glm::dot(delta, plane_.dv_)});
            }
            const auto uv    = overlay_.Position(node);
            const auto along = glm::dot(uv.x * plane_.du_ + uv.y * plane_.dv_, tangent);
            events_.emplace_back(along, glm::uvec2(node, sides));
        }
        if (events_.empty()) {
            continue;
        }
        if (!(glm::length(tangent) > 0.)) {
            return false;
        }

        /*
         * The line direction puts the material on the left. Sweep all loops
         * together so holes split a run and tangent vertices toggle twice.
         */
        std::ranges::sort(events_, {}, &std::pair<double, glm::uvec2>::first);
        unsigned open = 0, previous = kUnset;
        for (std::size_t j = 0; j < events_.size();) {
            const auto current = events_[j].second.x;
            if (open) {
                overlay_.Add(previous, current, open);
            }
            do {
                open ^= events_[j++].second.y;
            } while (j < events_.size() && events_[j].second.x == current);
            previous = current;
        }
        if (open) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Emits all surviving faces on one support with shared world-space vertex indices.
 * @param a First operand.
 * @param b Second operand.
 * @param op Selection rule.
 * @param plane Orthonormal support.
 * @param epsilon Model-space resolution.
 * @param points Shared vertex table.
 * @param faces Candidate faces.
 * @return True if both limiting sections and the resulting contours are regular.
 */
bool Sections::Evaluate(
    const Body&              a,
    const Body&              b,
    BoolOp                   op,
    const PlaneForm&         plane,
    double                   epsilon,
    std::vector<Point>&      points,
    std::vector<PlanarFace>& faces) {
    plane_   = plane;
    normal_  = glm::cross(plane.du_, plane.dv_);
    epsilon_ = epsilon;
    overlay_.Reset(epsilon);
    local_.clear();
    if (!Slice(a, 1) || !Slice(b, 4) || !overlay_.Resolve(op, local_)) {
        return false;
    }

    /*
     * The local chart always uses XY. Reverse the support sense for a
     * surviving face pointing against the chosen normal, preserving its ring order.
     */
    for (auto& face : local_) {
        face.reversed_ = face.plane_->dv_.y < 0.;
        face.plane_    = plane;
        for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
            for (auto& id : i ? face.holes_[i - 1] : face.outer_) {
                const auto uv = overlay_.Position(id);
                const auto p  = plane.origin_ + uv.x * plane.du_ + uv.y * plane.dv_;
                id            = Vertex(points, p, epsilon);
            }
        }
        faces.push_back(std::move(face));
    }
    return true;
}

}
