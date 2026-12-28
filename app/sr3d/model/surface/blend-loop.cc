/** @file blend-loop.cc
 * @brief Constant fillets and chamfers on imported rims and orthogonal pockets.
 *
 * A selected cap loop has a rolling section at every join. The same section
 * bounds both neighbouring bands. Move the original side vertices along their
 * generators, replace the cap loop and retain the identities of unrelated trims.
 */
#include "exact.h"
#include "solid/construct/patch.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace XOS::Sr3d::Detail {
namespace {
using Id             = uint32_t;
using P              = glm::dvec3;
constexpr double eps = 1.e-8;

struct Perimeter {
    const CAD::Body&              body;
    const CAD::Boundary&          shell;
    const double                  radius;
    const bool                    round;
    std::vector<P>                points;
    std::vector<CAD::TrimmedFace> faces;
    std::vector<CAD::CurveEdge>   curves;
    std::set<Id>                  replaced;
    double                        sign = 0.;

    // The neighbouring wall must be perpendicular and extend farther than
    // the requested setback. A boss foot and a convex rim have opposite signs.
    bool Wall(const CAD::EdgeUse& use, P n) {
        const auto& back      = shell.uses_[use.twin_];
        const auto& next      = shell.uses_[back.next_];
        const auto  delta     = points[shell.uses_[next.next_].vertex_] - points[next.vertex_];
        double      d         = glm::dot(delta, n);
        const auto& generator = shell.geometry_->curves_[next.edge_];
        if (std::abs(d) <= radius + eps || glm::length(delta - d * n) > eps ||
            (generator && generator->Controls().size() != 2)) {
            return false;
        }
        replaced.insert(next.edge_);
        replaced.insert(use.edge_);
        if (!sign) {
            sign = d < 0. ? 1. : -1.;
        }
        if (sign * d >= 0.) {
            return false;
        }
        auto&       surface = faces[shell.loops_[back.loop_].face_].surface_;
        const auto& trim    = shell.geometry_->curves_[use.edge_];
        if (!trim || trim->Controls().size() == 2) {
            const auto* plane = std::get_if<CAD::PlaneForm>(surface.Form());
            return plane && std::abs(glm::dot(n, glm::cross(plane->du_, plane->dv_))) < eps;
        }
        const auto* wall = surface.CylinderSupport();
        if (!wall || glm::length(glm::cross(n, wall->z_)) > eps) {
            return false;
        }
        const auto     axis = wall->z_;
        CAD::PlaneForm frame{wall->origin_, wall->x_, glm::cross(axis, wall->x_)};
        auto           range = *surface.Domain().range_[1];
        const int      end   = glm::dot(axis, n) * sign > 0. ? 1 : 0;
        range[end] -= glm::dot(axis, n) * sign * radius;
        if (range.x + eps >= range.y) {
            return false;
        }
        surface =
            CAD::Surface::CylinderPatch(frame, wall->radius_, *surface.Domain().range_[0], range);
        return bool(surface);
    }

    // The new strip runs from the inset cap (U=0) to the shortened wall
    // (U=1), and along the original directed edge in V.
    bool Band(Id h, P n, Id top, Id edge, Id nextTop, Id nextEdge) {
        const auto& use  = shell.uses_[h];
        const auto& back = shell.uses_[use.twin_];
        Id          a = use.vertex_, b = back.vertex_;
        auto        p = shell.vertices_[a], q = shell.vertices_[b];
        auto        curve = body.EdgeCurve(use.edge_);
        if (!curve) {
            return false;
        }
        auto interval = curve->Interval();
        bool reverse  = shell.edges_[use.edge_].x != h;
        auto tangent  = curve->Tangent(reverse ? interval.y : interval.x);
        if (!tangent) {
            return false;
        }
        P t      = reverse ? -*tangent : *tangent;
        P inward = glm::cross(n, t);
        if (std::abs(glm::length(inward) - 1.) > eps) {
            return false;
        }
        points[a]    = p - sign * radius * n;
        points[top]  = p + radius * inward;
        auto section = round ? CAD::Curve::Arc(
                                   points[a] + radius * inward,
                                   sign * radius * n,
                                   sign * t,
                                   std::numbers::pi / 2.)
                             : CAD::Curve::LineChecked(points[top], points[a]);
        if (!section) {
            return false;
        }
        if (round) {
            curves.push_back({
                {top, a},
                *section, edge + 1
            });
        }

        const auto   wall = shell.loops_[back.loop_].face_;
        CAD::Surface band;
        if (auto axis = faces[wall].surface_.CylinderSupport()) {
            auto center = axis->origin_ + n * glm::dot(n, p - axis->origin_);
            auto radial = p - center;
            if (glm::dot(points[top] - center, radial) <= eps) {
                return false;
            }
            auto   rotation = glm::normalize(glm::cross(radial, t));
            double degrees  = glm::degrees(std::atan2(
                glm::length(glm::cross(radial, q - center)), glm::dot(radial, q - center)));
            band            = CAD::Surface::RevolveNurbs(*section, center, rotation, degrees, true);
            if (!band) {
                return false;
            }
            const auto r    = *band.Domain().range_[0];
            auto       cap  = band.IsoCurveChecked(0, r.x);
            auto       side = band.IsoCurveChecked(0, r.y);
            if (!cap || !side) {
                return false;
            }
            curves.push_back({
                {top, nextTop},
                *cap, edge
            });
            curves.push_back({
                {a, b},
                *side, use.edge_ + 1
            });
        } else {
            band = CAD::Extrude(*section, q - p);
            if (!band) {
                return false;
            }
        }
        auto& patch     = faces.emplace_back();
        patch.surface_  = std::move(band);
        patch.outer_    = {top, a, b, nextTop};
        patch.edge_ids_ = {edge + 1, use.edge_ + 1, nextEdge + 1, edge};
        return true;
    }

    void Copy(Id count) {
        const auto& g = *shell.geometry_;
        points        = shell.vertices_;
        faces.reserve(shell.faces_.size() + count);
        for (Id i = 0; i < shell.faces_.size(); ++i) {
            auto& face        = faces.emplace_back();
            face.surface_     = g.surfaces_[i];
            face.reversed_    = g.reversed_[i];
            face.uncertainty_ = g.uncertainty_;
            for (const auto& loop : body.FaceLoops(i)) {
                auto& vertices = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
                for (Id k = 0; k < loop.size_; ++k) {
                    const auto& use = shell.uses_[loop.first_ + k];
                    vertices.push_back(use.vertex_);
                    face.edge_ids_.push_back(use.edge_ + 1);
                }
            }
        }
    }

    bool Loop(Id cap, Id ring, Id first, Id count) {
        const auto& plane = shell.faces_[cap].plane_;
        const auto  n     = glm::normalize(glm::cross(plane.du_, plane.dv_));
        for (Id i = 0; i < count; ++i) {
            if (!Wall(shell.uses_[first + i], n)) {
                return false;
            }
        }
        const Id base = points.size(),
                 edge = shell.edges_.size() + 1 + 2 * (base - shell.vertices_.size());
        points.resize(base + count);
        auto&    face     = faces[cap];
        auto&    vertices = ring ? face.holes_[ring - 1] : face.outer_;
        const Id offset   = first - body.FaceLoops(cap).front().first_;
        for (Id i = 0; i < count; ++i) {
            const Id next              = (i + 1) % count;
            vertices[i]                = base + i;
            face.edge_ids_[offset + i] = edge + 2 * i;
            if (!Band(first + i, n, base + i, edge + 2 * i, base + next, edge + 2 * next)) {
                return false;
            }
        }
        return true;
    }

    // On an opening the cap edges *extend* to meet a new tangent rail.
    // Both end planes must be perpendicular. The section swept over the
    // full length has a known volume, independently checked after sewing.
    CAD::Body Straight(Id id) {
        const auto& trim = shell.geometry_->curves_[id];
        if (trim && trim->Controls().size() != 2) {
            return {};
        }
        const auto  pair = shell.edges_[id];
        const auto& use  = shell.uses_[pair.x];
        const auto& back = shell.uses_[pair.y];
        const Id    a = use.vertex_, b = back.vertex_;
        auto        faceOf = [&](const auto& e) { return shell.loops_[e.loop_].face_; };
        const Id    cap = faceOf(use), side = faceOf(back);
        auto        normal = [&](Id face) {
            const auto& plane = shell.faces_[face].plane_;
            if (!std::get_if<CAD::PlaneForm>(shell.geometry_->surfaces_[face].Form())) {
                return P{};
            }
            return glm::normalize(glm::cross(plane.du_, plane.dv_));
        };
        P n = normal(cap), m = normal(side);
        if (glm::length(n) < .5 || glm::length(m) < .5 || std::abs(glm::dot(n, m)) > eps) {
            return {};
        }
        const auto delta  = shell.vertices_[b] - shell.vertices_[a];
        const auto length = glm::length(delta);
        if (!(length > eps)) {
            return {};
        }
        auto t      = delta / length;
        auto inward = glm::cross(n, t);
        sign        = glm::dot(inward, m) > 0. ? -1. : 1.;
        if (glm::length(inward + sign * m) > eps) {
            return {};
        }

        const Id base = shell.vertices_.size(), edge = shell.edges_.size() + 1;
        Copy(1);
        points.resize(base + 2);
        points[b]        = shell.vertices_[b] - sign * radius * n;
        points[base + 1] = shell.vertices_[b] + radius * inward;
        if (!Band(pair.x, n, base, edge, base + 1, edge + 2)) {
            return {};
        }
        if (round) {
            auto section = CAD::Curve::Arc(
                points[b] + radius * inward, sign * radius * n, sign * t, std::numbers::pi / 2.);
            if (!section) {
                return {};
            }
            curves.push_back({
                {base + 1, b},
                *section, edge + 3
            });
        }
        unsigned corners = 0;
        for (Id i = 0; i < shell.faces_.size(); ++i) {
            auto& face   = faces[i];
            Id    loopId = 0, offset = 0;
            for (const auto& loop : body.FaceLoops(i)) {
                auto& verts = loopId ? face.holes_[loopId - 1] : face.outer_;
                ++loopId;
                for (Id j = 0; j < loop.size_; ++j) {
                    const auto& corner = shell.uses_[loop.first_ + j];
                    Id          v      = corner.vertex_;
                    if (v != a && v != b) {
                        continue;
                    }
                    ++corners;
                    const auto& trim = shell.geometry_->curves_[corner.edge_];
                    if (trim && trim->Controls().size() != 2) {
                        return {};
                    }
                    replaced.insert(corner.edge_);
                    // A shortening edge must not collapse or reverse. The cap
                    // and the wall can also extend into a pocket corner.
                    if (corner.edge_ != id) {
                        const auto end   = shell.uses_[corner.next_].vertex_;
                        const auto along = shell.vertices_[end] - shell.vertices_[v];
                        const auto start = i == cap || (i != side && v == a)
                                               ? points[v == a ? base : base + 1]
                                               : points[v];
                        if (glm::dot(points[end] - start, along) <= eps * glm::length(along)) {
                            return {};
                        }
                    }
                    Id top = v == a ? base : base + 1;
                    if (i == cap) {
                        verts[j] = top;
                        if (v == a) {
                            face.edge_ids_[offset + j] = edge;
                        }
                    } else if (i != side) {
                        if (std::abs(glm::dot(normal(i), t)) < 1. - eps) {
                            return {};
                        }
                        verts.insert(verts.begin() + j + (v == a), top);
                        face.edge_ids_.insert(
                            face.edge_ids_.begin() + offset + j, v == a ? edge + 1 : edge + 3);
                    }
                }
                offset += verts.size();
            }
        }
        if (corners != 6) {
            return {};
        }
        auto         result  = Finish();
        const double removed = length * radius * radius * (round ? 1. - std::numbers::pi / 4. : .5);
        if (!result ||
            std::abs(sign * (body.Volume() - result.Volume()) - removed) > 1.e-9 * body.Volume()) {
            return {};
        }
        return result;
    }

    CAD::Body Finish() {
        const auto& g = *shell.geometry_;
        for (Id i = 0; i < shell.edges_.size(); ++i) {
            if (replaced.contains(i) || !g.curves_[i]) {
                continue;
            }
            auto pair = shell.edges_[i];
            curves.push_back({
                {shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_},
                *g.curves_[i], i + 1
            });
        }
        auto result = CAD::Body::FromPatches(points, faces, curves);
        if (!result || !(sign * (body.Volume() - result.Volume()) > 0.)) {
            return {};
        }
        return result;
    }
};
}

CAD::Body BlendTrims(const CAD::Body& body, const SurfaceOperation& op) {
    const auto& shell = body.Shell();
    if (!shell.geometry_ || op.ids_.empty() || op.ids_.size() > 1024) {
        return {};
    }
    Perimeter blend{
        body, shell, std::abs(op.amount_), op.tool_ == SurfaceTool::ROUND && op.amount_ > 0.};
    if (op.ids_.size() == 1) {
        return blend.Straight(op.ids_.front());
    }
    // A multi-selection is atomic. Consume only complete tangent loops and
    // assign disjoint edge identities even when two loops share the same cap.
    std::set<Id> selected(op.ids_.begin(), op.ids_.end());
    blend.Copy(selected.size());
    for (Id face = 0; face < shell.faces_.size() && !selected.empty(); ++face) {
        if (!std::get_if<CAD::PlaneForm>(shell.geometry_->surfaces_[face].Form())) {
            continue;
        }
        Id index = 0;
        for (const auto& loop : body.FaceLoops(face)) {
            auto edge  = [&](Id i) { return shell.uses_[loop.first_ + i].edge_; };
            bool match = loop.size_ <= selected.size();
            for (Id k = 0; match && k < loop.size_; ++k) {
                match = selected.contains(edge(k));
            }
            if (match) {
                if (!blend.Loop(face, index, loop.first_, loop.size_)) {
                    return {};
                }
                for (Id k = 0; k < loop.size_; ++k) {
                    selected.erase(edge(k));
                }
            }
            ++index;
        }
    }
    return selected.empty() ? blend.Finish() : CAD::Body{};
}
}
