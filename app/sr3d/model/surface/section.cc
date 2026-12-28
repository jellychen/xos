/** @file section.cc
 * @brief Plane sections through planar trims and natural parameter lines.
 *
 * A hole intersected by the cut becomes an open notch. Pair intersections
 * across the entire planar face, then assemble its rings and the closing cap
 * from the same oriented edge records. No sampled mesh enters the new solid.
 */
#include "exact.h"
#include "solid/construct/patch.h"
#include "solid/curve/joints.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

namespace XOS::Sr3d::Detail {
namespace {
using P              = glm::dvec3;
using Id             = uint32_t;
constexpr double eps = 1.e-8;

struct Link {
    Id a, b, id;

    Link Reverse() const {
        return {b, a, id};
    }
};

struct Section {
    const CAD::Body&                       body;
    const CAD::Boundary&                   shell;
    CAD::PlaneForm                         plane;
    P                                      normal;
    std::vector<P>                         points;
    std::vector<std::optional<Link>>       clips;
    std::vector<std::optional<CAD::Curve>> curves;
    std::vector<CAD::Surface>              supports;
    std::vector<CAD::TrimmedFace>          faces;
    std::map<Id, Link>                     boundary;

    double Distance(P p) const {
        auto d = glm::dot(normal, p - plane.origin_);
        return std::abs(d) < eps ? 0. : d;
    }

    // Root on a single crossing span, in native parameter coordinates.
    std::optional<double> Root(glm::dvec2 range, auto evaluate) const {
        auto a = evaluate(range.x), b = evaluate(range.y);
        if (!a || !b || !(Distance(*a) * Distance(*b) < 0.)) {
            return {};
        }
        for (int i = 0; i < 56; ++i) {
            auto mid = std::midpoint(range.x, range.y);
            auto p   = evaluate(mid);
            if (!p) {
                return {};
            }
            double d = glm::dot(normal, *p - plane.origin_);
            if (std::abs(d) < 1.e-13) {
                return mid;
            }
            range[(d < 0.) == (Distance(*a) < 0.) ? 0 : 1] = mid;
        }
        return std::midpoint(range.x, range.y);
    }

    // A plane offset from the axis can cross the same semicircle twice.
    // On a complete, unbranched circular wall the generator is just a UV seam.
    // Rotate that seam onto the radial extrema of the cut, keeping both caps,
    // the axis and every homogeneous weight fixed. Each half now crosses once.
    bool OrientWall(Id id) {
        const auto* axis = supports[id].CylinderSupport();
        if (!axis || body.FaceEdges(id).size() != 4 ||
            std::abs(glm::dot(axis->z_, normal)) > 1.e-12 ||
            std::abs(Distance(axis->origin_)) >= axis->radius_) {
            return true;
        }
        const P      z = axis->z_, origin = axis->origin_;
        const auto   radial = [&](P p) { return p - origin - z * glm::dot(p - origin, z); };
        std::set<Id> vertices, edges;
        Id           other = id;
        auto         half  = [&](Id face, Id expected) {
            if (body.FaceEdges(face).size() != 4) {
                return false;
            }
            for (const auto& use : body.FaceEdges(face)) {
                const auto& mate  = shell.loops_[shell.uses_[use.twin_].loop_];
                const auto& curve = curves[use.edge_];
                auto        a = points[use.vertex_], b = points[shell.uses_[use.next_].vertex_];
                if (curve && curve->Controls().size() > 2) {
                    if (mate.size_ != 2 ||
                        !std::get_if<CAD::PlaneForm>(supports[mate.face_].Form()) ||
                        glm::length(radial(a) + radial(b)) > eps ||
                        Distance(a) * Distance(b) < 0. ||
                        (Distance(a) == 0. && Distance(b) == 0.)) {
                        return false;
                    }
                } else {
                    if (mate.face_ == face || glm::length(radial(a) - radial(b)) > eps) {
                        return false;
                    }
                    if (face == id && other == id) {
                        other = mate.face_;
                    }
                    if (mate.face_ != (face == id ? other : expected)) {
                        return false;
                    }
                }
                vertices.insert(use.vertex_);
                edges.insert(use.edge_);
            }
            return true;
        };
        if (!half(id, id) || other <= id || !supports[other].CylinderSupport() ||
            !half(other, id) || vertices.size() != 4 || edges.size() != 6) {
            return true;
        }
        const auto ref = glm::normalize(radial(points[*vertices.begin()]));
        const auto c = glm::dot(ref, normal), s = glm::dot(glm::cross(ref, normal), z);
        auto       rotate = [&](P d) {
            return d * c + glm::cross(z, d) * s + z * glm::dot(z, d) * (1. - c);
        };
        for (Id face : {id, other}) {
            auto&          support = supports[face];
            auto           wall    = support.CylinderSupport();
            const auto     x       = rotate(wall->x_);
            CAD::PlaneForm frame{wall->origin_, x, glm::cross(wall->z_, x)};
            support = CAD::Surface::CylinderPatch(
                frame, wall->radius_, *support.Domain().range_[0], *support.Domain().range_[1]);
            if (!support) {
                return false;
            }
        }
        for (Id v : vertices) {
            points[v] = origin + rotate(points[v] - origin);
        }
        for (Id edge : edges) {
            auto& curve = curves[edge];
            if (!curve) {
                continue;
            }
            std::vector<glm::dvec4> controls;
            for (auto p : curve->Controls()) {
                auto center = origin * p.w;
                controls.emplace_back(center + rotate(P(p) - center), p.w);
            }
            curve = CAD::Curve::Create(curve->Space(), controls);
            if (!curve) {
                return false;
            }
        }
        return true;
    }

    static std::optional<P> Midpoint(const CAD::Curve& curve) {
        const auto r = curve.Space().Range();
        return curve.Point(std::midpoint(r.x, r.y));
    }

    bool ClipEdges() {
        clips.resize(shell.edges_.size());
        curves   = shell.geometry_->curves_;
        supports = shell.geometry_->surfaces_;
        for (Id i = 0; i < supports.size(); ++i) {
            if (!OrientWall(i)) {
                return false;
            }
        }
        for (Id i = 0; i < clips.size(); ++i) {
            auto       pair = shell.edges_[i];
            auto       a = shell.uses_[pair.x].vertex_, b = shell.uses_[pair.y].vertex_;
            const auto x = Distance(points[a]), y = Distance(points[b]);
            auto&      curve = curves[i];
            if (x * y < 0.) {
                if (curve) {
                    const auto range = curve->Space().Range();
                    auto       t     = Root(range, [&](double t) { return curve->Point(t); });
                    if (!t) {
                        return false;
                    }
                    auto p = curve->Point(*t);
                    // Split snaps to nearby knots. An asymmetric blend can
                    // shift the mass center by less than that snap distance.
                    // Keep the actual intersection and the trim in agreement.
                    auto cut = x < 0. ? curve->Segment(range.x, *t) : curve->Segment(*t, range.y);
                    if (!p || !cut) {
                        return false;
                    }
                    points.push_back(*p);
                    curve = std::move(cut);
                } else {
                    points.push_back(glm::mix(points[a], points[b], x / (x - y)));
                }
                (x > 0. ? a : b) = Id(points.size() - 1);
            } else if (x == 0. && y == 0. && curve) {
                // A semicircle can have both ends on the cutting plane.
                const auto mid = Midpoint(*curve);
                if (!mid) {
                    return false;
                }
                if (Distance(*mid) > 0.) {
                    continue;
                }
            } else if (x > 0. || y > 0.) {
                continue;
            }
            clips[i] = Link{a, b, i};
        }
        return true;
    }

    // Split a tensor wall only if the *whole* isocurve is on the plane.
    // A tilted section through a cylinder is not a straight or circular cut.
    bool Iso(CAD::Surface& support, Link& link) {
        auto ranges = support.Domain().range_;
        if (!ranges[0] || !ranges[1]) {
            return false;
        }
        for (int k : {0, 1}) {
            const auto other = *ranges[1 - k];
            auto       eval  = [&](double t) {
                double s = std::midpoint(other.x, other.y);
                return k ? support.Point(s, t) : support.Point(t, s);
            };
            auto t = Root(*ranges[k], eval);
            if (!t) {
                continue;
            }
            auto iso = support.IsoCurveChecked(k, *t);
            if (!iso) {
                continue;
            }
            const auto range = iso->Space().Range();
            auto       a = iso->Point(range.x), b = iso->Point(range.y);
            if (!a || !b) {
                continue;
            }
            bool reverse = glm::distance(*a, points[link.b]) < eps;
            if (glm::distance(*a, points[reverse ? link.b : link.a]) > eps ||
                glm::distance(*b, points[reverse ? link.a : link.b]) > eps) {
                continue;
            }
            bool straight = true;
            for (auto p : iso->Controls()) {
                P point = P(p) / p.w;
                if (Distance(point) != 0.) {
                    return false;
                }
                if (glm::length(glm::cross(point - *a, *b - *a)) > eps * glm::distance(*a, *b)) {
                    straight = false;
                }
            }
            auto start = eval(ranges[k]->x);
            if (!start) {
                return false;
            }
            auto interval                           = *ranges[k];
            interval[Distance(*start) < 0. ? 1 : 0] = *t;
            // Retain the analytic cylinder tag. A generic tensor segment loses
            // the radial clearance proof for a bore passing through a boss.
            if (auto wall = support.CylinderSupport()) {
                CAD::PlaneForm frame{wall->origin_, wall->x_, glm::cross(wall->z_, wall->x_)};
                support = CAD::Surface::CylinderPatch(
                    frame, wall->radius_, k == 0 ? interval : other, k == 1 ? interval : other);
            } else {
                support = support.Segment(k, interval.x, interval.y);
            }
            if (!support) {
                return false;
            }
            if (!straight) {
                curves[link.id] = std::move(*iso);
            }
            return true;
        }
        return false;
    }

    // Between the two rims a transverse plane intersects each cylinder
    // generator once. Axial projection is affine, so projecting homogeneous
    // poles preserves both the exact ellipse and the original parameter.
    bool ObliqueWall(Id id, CAD::Surface& support, const Link& link) {
        // STEP may encode a previously cut cylinder as a ruled spline.
        // Require two rows with matching weights and parallel generators.
        const auto* net = support.ControlNet();
        const auto height = support.Domain().range_[1];
        if (!net || !height || net->basis_[1].Degree() != 1 || net->basis_[1].Count() != 2)
            return false;
        auto low = support.IsoCurveChecked(1, height->x);
        auto high = support.IsoCurveChecked(1, height->y);
        if (!low || !high || low->Space() != high->Space()) return false;
        const auto first = low->Controls().front(), last = high->Controls().front();
        const auto delta = P(last) - P(first);
        if (!(glm::length(delta) > eps)) return false;
        const auto axis = glm::normalize(delta);
        const double slope = glm::dot(normal, axis);
        if (std::abs(slope) < 1.e-10) return false;
        const bool keepLow = slope > 0.;
        const auto& rim = keepLow ? low : high;
        // A quadratic rim can clear the plane despite a control point on
        // the other side. Refine both rows alike until their convex hulls
        // certify clearance. No sampled approximation enters the new wall.
        auto clears = [&](const CAD::Curve& curve, double sign) {
            return std::ranges::all_of(curve.Controls(), [&](auto p) {
                return sign * glm::dot(normal, P(p) - plane.origin_ * p.w) > eps * p.w;
            });
        };
        auto clear = [&] { return clears(*low, keepLow ? -1. : 1.) &&
                                  clears(*high, keepLow ? 1. : -1.); };
        const bool elevate = !clear();
        if (elevate) {
            if (low->Controls().size() != 3 || low->Space().Degree() != 2) return false;
            low = CAD::ElevateDegree(*low, 8);
            high = CAD::ElevateDegree(*high, 8);
            if (!low || !high || !clear()) return false;
        }
        std::vector<glm::dvec4> poles;
        for (size_t i = 0; i < low->Controls().size(); ++i) {
            const auto a = low->Controls()[i], b = high->Controls()[i];
            if (!(a.w > 0.) || a.w != b.w) return false;
            const auto span = P(b) - P(a);
            if (glm::length(glm::cross(span, axis)) > 1.e-10 * a.w) return false;
            const double travel = glm::dot(normal, plane.origin_ * a.w - P(a)) / slope;
            poles.emplace_back(P(a) + travel * axis, a.w);
        }
        auto cut = CAD::Curve::Create(rim->Space(), poles);
        if (!cut) return false;
        const auto range = cut->Space().Range();
        auto a = cut->Point(range.x), b = cut->Point(range.y);
        if (!a || !b) return false;
        auto connects = [&](Id i, Id j) {
            return glm::distance(*a, points[i]) < eps && glm::distance(*b, points[j]) < eps;
        };
        if (!connects(link.a, link.b) && !connects(link.b, link.a)) return false;
        auto patch = keepLow ? CAD::Ruled(*rim, *cut) : CAD::Ruled(*cut, *rim);
        if (!patch) return false;
        if (elevate) {
            for (auto use : body.FaceEdges(id)) {
                auto& curve = curves[use.edge_];
                if (!clips[use.edge_] || !curve || curve->Controls().size() <= 2) continue;
                curve = CAD::ElevateDegree(*curve, 8);
                if (!curve) return false;
            }
        }
        support = std::move(patch);
        curves[link.id] = std::move(*cut);
        return true;
    }

    bool Rings(
        std::vector<Link> links,
        CAD::Surface      surface,
        bool              reversed,
        P                 outward,
        bool              cap = false) {
        std::map<Id, Link> from;
        for (const auto& edge : links) {
            if (!from.emplace(edge.a, edge).second) {
                return false;
            }
            if (!cap) {
                auto [it, added] = boundary.emplace(edge.id, edge);
                if (!added) {
                    if (it->second.a != edge.b || it->second.b != edge.a) {
                        return false;
                    }
                    boundary.erase(it);
                }
            }
        }
        std::vector<std::vector<Link>> outer, holes;
        while (!from.empty()) {
            std::vector<Link> ring;
            auto              at = from.begin()->first;
            P                 area{};
            const auto        origin = points[at];
            do {
                auto it = from.find(at);
                if (it == from.end()) {
                    return false;
                }
                auto e = it->second;
                from.erase(it);
                ring.push_back(e);
                auto a = points[e.a] - origin, b = points[e.b] - origin;
                if (auto& curve = curves[e.id]) {
                    auto p = Midpoint(*curve);
                    if (!p) {
                        return false;
                    }
                    area += glm::cross(a, *p - origin) + glm::cross(*p - origin, b);
                } else {
                    area += glm::cross(a, b);
                }
                at = e.b;
            } while (at != ring.front().a);
            (glm::dot(area, outward) < 0. ? holes : outer).push_back(std::move(ring));
        }
        if (outer.empty() || (outer.size() > 1 && !holes.empty())) {
            return false;
        }
        for (const auto& loop : outer) {
            auto& face        = faces.emplace_back();
            face.surface_     = surface;
            face.reversed_    = reversed;
            face.uncertainty_ = shell.geometry_->uncertainty_;
            auto write        = [&](auto& vertices, const auto& ring) {
                for (auto edge : ring) {
                    vertices.push_back(edge.a);
                    face.edge_ids_.push_back(edge.id + 1);
                }
            };
            write(face.outer_, loop);
            for (const auto& hole : holes) {
                write(face.holes_.emplace_back(), hole);
            }
        }
        return true;
    }

    bool Face(Id id) {
        bool inside = false, outside = false;
        auto classify = [&](P p) {
            double d = Distance(p);
            inside |= d < 0.;
            outside |= d > 0.;
        };
        std::vector<Link> links;
        std::map<Id, int> ends;
        for (auto use : body.FaceEdges(id)) {
            classify(points[use.vertex_]);
            if (curves[use.edge_]) {
                auto mid = Midpoint(*curves[use.edge_]);
                if (!mid) {
                    return false;
                }
                classify(*mid);
            }
            if (auto clipped = clips[use.edge_]) {
                if (use.vertex_ != shell.uses_[shell.edges_[use.edge_].x].vertex_) {
                    *clipped = clipped->Reverse();
                }
                links.push_back(*clipped);
                ++ends[clipped->a];
                --ends[clipped->b];
            }
        }
        if (!inside) {
            return true;
        }
        auto       surface = supports[id];
        const bool flat    = std::get_if<CAD::PlaneForm>(surface.Form()) != nullptr;
        const auto frame   = shell.faces_[id].plane_;
        P          outward = flat ? glm::cross(frame.du_, frame.dv_) : P(0.);
        if (outside) {
            std::vector<Id> open;
            for (auto [vertex, degree] : ends) {
                if (!degree) {
                    continue;
                }
                if (std::abs(degree) != 1 || Distance(points[vertex]) != 0.) {
                    return false;
                }
                open.push_back(vertex);
            }
            if (open.empty() || open.size() % 2 || (!flat && open.size() != 2)) {
                return false;
            }
            if (flat) {
                auto axis = glm::cross(outward, normal);
                std::ranges::sort(open, {}, [&](Id v) { return glm::dot(points[v], axis); });
            }
            for (size_t i = 0; i < open.size(); i += 2) {
                Id a = open[i], b = open[i + 1];
                if (ends[a] + ends[b] != 0) {
                    return false;
                }
                if (ends[a] > 0) {
                    std::swap(a, b);
                }
                auto& link = links.emplace_back(a, b, Id(curves.size()));
                curves.emplace_back();
                if (!flat && !Iso(surface, link) && !ObliqueWall(id, surface, link)) {
                    return false;
                }
            }
        }
        return Rings(std::move(links), surface, shell.geometry_->reversed_[id], outward);
    }

    CAD::Body Build() {
        if (!ClipEdges()) {
            return {};
        }
        for (Id i = 0; i < shell.faces_.size(); ++i) {
            if (!Face(i)) {
                return {};
            }
        }
        std::vector<Link> cap;
        for (auto [id, e] : boundary) {
            if (Distance(points[e.a]) || Distance(points[e.b])) {
                return {};
            }
            cap.push_back(e.Reverse());
        }
        if (!Rings(std::move(cap), CAD::Surface::Plane(plane), false, normal, true)) {
            return {};
        }

        std::vector<P>           used;
        std::map<Id, Id>         mapping;
        std::map<Id, glm::uvec2> edges;
        for (auto& face : faces) {
            size_t i     = 0;
            auto   index = [&](auto& ring) {
                for (auto& v : ring) {
                    auto [it, added] = mapping.emplace(v, Id(used.size()));
                    if (added) {
                        used.push_back(points[v]);
                    }
                    v = it->second;
                }
                for (size_t j = 0; j < ring.size(); ++j) {
                    edges.emplace(
                        face.edge_ids_[i++] - 1, glm::uvec2(ring[j], ring[(j + 1) % ring.size()]));
                }
            };
            index(face.outer_);
            for (auto& hole : face.holes_) {
                index(hole);
            }
        }
        std::vector<CAD::CurveEdge> records;
        for (auto [id, vertices] : edges) {
            if (auto& curve = curves[id]) {
                auto first = curve->Point(curve->Space().Range().x);
                if (!first) {
                    return {};
                }
                if (glm::distance(*first, used[vertices.x]) >
                    glm::distance(*first, used[vertices.y])) {
                    std::swap(vertices.x, vertices.y);
                }
                records.push_back({vertices, *curve, id + 1});
            }
        }
        return CAD::Body::FromPatches(used, faces, records);
    }
};
}

CAD::Body SectionHalf(const CAD::Body& body, CAD::PlaneForm plane) {
    const auto& shell = body.Shell();
    if (!shell.geometry_ || shell.edges_.size() > 65536) {
        return {};
    }
    Section section{body, shell, plane, glm::cross(plane.du_, plane.dv_), shell.vertices_};
    return section.Build();
}
}
