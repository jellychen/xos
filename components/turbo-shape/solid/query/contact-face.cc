/**
 * @file contact-face.cc
 * @brief Classifies projected positions inside open planar trims, including holes.
 * @details Adapted from SolidCore flush_contact.rs and topology/face/p2.rs. See solid/NOTICE.
 */

#include "contact-face.h"

#include "solid/topo/edge-bounds.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds a plane enclosure from the edges of all its loops.
 * @param query Retained surface query.
 * @param index Associated snapshot data.
 * @param face Face number.
 * @return Frame and bounds, absent for a nonplanar or unresolved face.
 */
std::optional<ContactFace>
ContactFace::Read(const BodyQuery& query, const FaceIndex& index, std::size_t face) {
    const auto plane = query.FacePlane(face);
    if (!plane) {
        return {};
    }
    const auto& body = index.body_;
    const auto  uses = body.FaceEdges(face);
    if (uses.empty()) {
        return {};
    }
    ContactFace out{index, face, *plane, glm::cross(plane->du_, plane->dv_), {}, {}, {}};
    out.box_.face_ = face;
    out.low_ = out.high_ = out.UV(body.Shell().vertices_[uses.front().vertex_]);
    for (const auto& use : uses) {
        const auto& point = body.Shell().vertices_[use.vertex_];
        out.box_.low_     = glm::min(out.box_.low_, point);
        out.box_.high_    = glm::max(out.box_.high_, point);
        const auto uv     = out.UV(point);
        out.low_          = glm::min(out.low_, uv);
        out.high_         = glm::max(out.high_, uv);
        if (const auto* curve = out.Spline(use)) {
            const auto box = EdgeBounds(body, use.edge_);
            if (!box) {
                return {};
            }
            out.box_.low_  = glm::min(out.box_.low_, box->first);
            out.box_.high_ = glm::max(out.box_.high_, box->second);
            for (const auto h : curve->Controls()) {
                if (!(h.w > 0.)) {
                    return {};
                }
                const auto coord = out.UV(glm::dvec3(h) / h.w);
                out.low_         = glm::min(out.low_, coord);
                out.high_        = glm::max(out.high_, coord);
            }
        }
    }
    return out;
}

/**
 * @brief Walks every loop with a half-open crossing convention at shared vertices.
 * @param fixed Fixed axis, zero for U and one for V.
 * @param level Parameter held fixed.
 * @param cuts Sorted intersections, counting opposite tangencies twice.
 * @return True when every cut is resolved and the parity is even.
 */
bool ContactFace::Slice(unsigned fixed, double level, std::vector<double>& cuts) const {
    const unsigned  free   = 1 - fixed;
    const auto&     body   = index_.body_;
    const auto&     shell  = body.Shell();
    const auto      axis   = fixed ? frame_.du_ : frame_.dv_;
    const auto      offset = fixed ? frame_.dv_ : frame_.du_;
    const PlaneForm section{frame_.origin_ + level * offset, axis, normal_};
    cuts.clear();
    for (const auto& use : body.FaceEdges(face_)) {
        const auto* curve = Spline(use);
        if (!curve) {
            const auto a = UV(shell.vertices_[use.vertex_]);
            const auto b = UV(shell.vertices_[shell.uses_[use.next_].vertex_]);
            if ((a[fixed] > level) != (b[fixed] > level)) {
                cuts.push_back(
                    std::lerp(a[free], b[free], (level - a[fixed]) / (b[fixed] - a[fixed])));
            }
            continue;
        }
        const auto hit = SectionByPlane(*curve, section);
        if (!hit || !hit->parts_.empty()) {
            return false;
        }
        if (hit->in_plane_) {
            continue;
        }
        const auto  range  = curve->Space().Range();
        const auto& params = hit->parameters_;
        for (std::size_t i = 0; i < params.size(); ++i) {
            const auto t      = params[i];
            const auto before = i ? params[i - 1] : range.x;
            const auto after  = i + 1 < params.size() ? params[i + 1] : range.y;
            const auto a      = curve->Point(std::midpoint(before, t));
            const auto b      = curve->Point(std::midpoint(t, after));
            if (!a || !b) {
                return false;
            }
            const bool left  = before < t && UV(*a)[fixed] > level;
            const bool right = t < after && UV(*b)[fixed] > level;
            if (left != right) {
                cuts.push_back(hit->points_[i].x);
            }
        }
    }
    std::sort(cuts.begin(), cuts.end());
    return cuts.size() % 2 == 0;
}

/**
 * @brief Excludes boundary bands before accepting an interior parity.
 * @param p Projected point in world coordinates.
 * @return Open-domain membership or no value on unresolved geometry.
 */
std::optional<bool> ContactFace::Interior(glm::dvec3 p) const {
    const double band = 2. * ZoneTolerance();
    if (!box_.Near(p, band)) {
        return false;
    }
    if (index_.round_) {
        const auto&  wall   = *index_.round_->outer_;
        const auto   center = wall.origin_ + (face_ ? wall.height_ : 0.) * wall.z_;
        const double radius = glm::distance(p, center);
        const auto*  bore   = index_.round_->inner_;
        return radius < (face_ ? wall.end_radius_ : wall.radius_) - band &&
               (!bore || radius > bore->radius_ + band);
    }
    const auto& body   = index_.body_;
    const auto& shell  = body.Shell();
    const auto  q      = UV(p);
    bool        inside = false;
    for (const auto& use : body.FaceEdges(face_)) {
        const auto a = shell.vertices_[use.vertex_];
        const auto b = shell.vertices_[shell.uses_[use.next_].vertex_];
        if (Spline(use)) {
            const auto hit = ClosestEdgePoint(body, use.edge_, p);
            if (!hit) {
                return {};
            }
            if (hit->distance_ <= band) {
                return false;
            }
        } else {
            const auto   d = b - a;
            const double t = std::clamp(glm::dot(p - a, d) / glm::dot(d, d), 0., 1.);
            if (glm::distance(p, a + t * d) <= band) {
                return false;
            }
            const auto x = UV(a), y = UV(b);
            if ((x.y > q.y) != (y.y > q.y)) {
                inside ^= q.x < x.x + (y.x - x.x) * ((q.y - x.y) / (y.y - x.y));
            }
        }
    }
    if (index_.Exact(face_)) {
        return inside;
    }
    std::vector<double> cuts;
    for (unsigned fixed : {1u, 0u}) {
        if (Slice(fixed, q[fixed], cuts)) {
            return (std::lower_bound(cuts.begin(), cuts.end(), q[1 - fixed]) - cuts.begin()) % 2 !=
                   0;
        }
    }
    return {};
}

}
