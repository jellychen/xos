/** @file operation.cc
 * @brief Exact direct modeling. Operations never mutate the source or its display triangles.
 */
#include "exact.h"
#include "solid/construct/patch.h"
#include "solid/construct/extrude.h"
#include "solid/construct/sweep.h"
#include "solid/split/split.h"
#include "solid/blend/blend.h"
#include "solid/blend/radius-spline.h"
#include "solid/blend/vertex-chamfer.h"
#include "solid/boolean/boolean.h"
#include "solid/offset/offset.h"
#include "solid/held/held-kernel.h"
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <numbers>

namespace XOS::Sr3d::Detail {
// Remove both caps of the completed sweep. Their indices depend on the
// profile and STEP ordering, so identify their supports geometrically.
CAD::Body ExtrusionWall(const CAD::Body& prism, const glm::dvec3& normal, double thickness) {
    if (!prism) return {};
    std::vector<size_t> caps;
    for (uint32_t i = 0; i < prism.Shell().faces_.size(); ++i) {
        auto plane = FacePlane(prism, i);
        if (plane && glm::length(glm::cross(plane->normal_, normal)) < 1.e-9)
            caps.push_back(i);
    }
    if (caps.size() != 2) return {};
    return CAD::Shell(prism, caps, thickness);
}

// Keep a circular sweep analytic across the support. A boolean between
// two half sweeps would introduce an extra seam in the conical wall.
CAD::Body DraftedDisk(glm::dvec3 center, double radius, const SketchPlane& plane,
                      const SurfaceOperation& op) {
    const auto axis = op.extrude_axis_.value_or(plane.normal_);
    if (glm::length(glm::cross(axis, plane.normal_)) > 1.e-12) return {};
    const double sign = glm::dot(axis, plane.normal_) < 0. ? -1. : 1.;
    const auto [low, high] = std::minmax({sign * op.amount_, -sign * op.secondary_});
    const double slope = sign * std::tan(glm::radians(op.extrude_draft_));
    const double bottom = radius - low * slope, top = radius - high * slope;
    if (!(bottom > 0. && top > 0. && high - low > 1.e-8)) return {};
    return CAD::Frustum(bottom, top, high - low, {center + low * plane.normal_, plane.u_, plane.v_});
}

CAD::Body DraftedSweep(std::span<const CAD::Curve> curves, const SketchPlane& plane,
                       const SurfaceOperation& op) {
    const auto axis = op.extrude_axis_.value_or(plane.normal_);
    if (glm::length(glm::cross(axis, plane.normal_)) > 1.e-12) return {};
    const auto lo = std::min(op.amount_, -op.secondary_);
    const auto hi = std::max(op.amount_, -op.secondary_);
    if (!(hi - lo > 1.e-8)) return {};
    // Anchor the wall slope at the original profile, even when both ends
    // are displaced. The opposite half expands where the first half shrinks.
    auto sweep = [&](double end) {
        const double sign = end < 0. ? -1. : 1.;
        return CAD::Extrude(curves, sign * axis, std::abs(end),
                            glm::radians(sign * op.extrude_draft_));
    };
    if (lo == 0. || hi == 0.) return sweep(lo == 0. ? hi : lo);
    if (lo < 0. && hi > 0.) {
        auto a = sweep(lo), b = sweep(hi);
        if (!a || !b) return {};
        auto parts = CAD::Boolean(a, b, CAD::BoolOp::UNION);
        if (!parts || parts->size() != 1) return {};
        return std::move(parts->front());
    }
    auto whole = sweep(lo > 0. ? hi : lo);
    if (!whole) return {};
    const auto near = lo > 0. ? lo : hi;
    auto split = CAD::SplitBody(whole, {plane.origin_ + near * axis, plane.u_, plane.v_});
    if (!split) return {};
    auto& keep = near * glm::dot(plane.normal_, axis) > 0. ? split->front_ : split->back_;
    if (keep.size() != 1) return {};
    return std::move(keep.front());
}

namespace {
using Tool   = SurfaceTool;
using Domain = SurfaceDomain;
using Point  = glm::dvec3;

using Bodies = std::vector<CAD::Body>;

// Keep the selected face and the stock independent. Use native loops and
// their winding, never the viewport triangulation or a fitted bounding box.
CAD::Body FacePrism(const CAD::Body& body, const SurfaceOperation& op) {
    if (op.ids_.size() != 1 || op.ids_[0] >= body.Shell().faces_.size()) {
        return {};
    }
    const auto id    = op.ids_[0];
    auto       plane = FacePlane(body, id);
    if (!plane) {
        return {};
    }
    const auto axis = op.extrude_axis_.value_or(plane->normal_);
    const auto alignment = glm::dot(axis, plane->normal_);
    if (std::abs(alignment) < 1.e-8) return {};
    const bool oblique = glm::length(glm::cross(axis, plane->normal_)) > 1.e-12;
    const double low = !oblique && alignment < 0. ? std::min(-op.amount_, op.secondary_)
                                                : std::min(op.amount_, -op.secondary_);
    const auto direction = oblique ? axis : plane->normal_;
    const double height = std::abs(op.amount_ + op.secondary_);
    if (!(height > 1.e-8)) {
        return {};
    }
    CAD::Region region;
    region.frame_     = {plane->origin_ + low * direction, plane->u_, plane->v_};
    const auto& shell = body.Shell();
    const auto& face  = shell.faces_[id];
    // A planar cap after filleting can contain both straight and curved
    // segments. Preserve loop order and the orientation of each edge use.
    auto swept = [&]() -> CAD::Body {
        const Point             shift = op.extrude_draft_ ? Point(0.) : low * direction;
        std::vector<CAD::Curve> curves;
        for (uint32_t i = 0; i < face.size_; ++i) {
            auto loop = body.LoopEdges(face.first_ + i);
            if (loop.empty()) {
                return {};
            }
            for (size_t j = 0; j < loop.size(); ++j) {
                const auto& use  = loop[j];
                auto        edge = body.EdgeCurve(use.edge_);
                if (!edge) {
                    return {};
                }
                auto a       = shell.vertices_.at(use.vertex_);
                auto b       = shell.vertices_.at(loop[(j + 1) % loop.size()].vertex_);
                auto segment = CAD::Curve::LineChecked(a + shift, b + shift);
                if (edge->Kind() != CAD::EdgeKind::LINE) {
                    auto arc = edge->Circle();
                    auto mid = shell.EdgePoint(use.edge_, .5);
                    if (!arc || !mid) {
                        return {};
                    }
                    const auto   radius = a - arc->center_;
                    const double sign =
                        glm::dot(glm::cross(radius, *mid - arc->center_), arc->axis_);
                    const double sweep = std::copysign(std::abs(arc->end_ - arc->start_), sign);
                    segment = CAD::Curve::Arc(arc->center_ + shift, radius, arc->axis_, sweep);
                }
                if (!segment) {
                    return {};
                }
                curves.push_back(std::move(*segment));
            }
        }
        if (op.extrude_draft_) return DraftedSweep(curves, *plane, op);
        return CAD::Extrude(curves, height * direction);
    };
    std::optional<CAD::SpatialArc> disk;
    std::vector<CAD::SpatialArc>   holes;
    for (uint32_t i = 0; i < face.size_; ++i) {
        std::vector<glm::dvec2>        ring;
        std::optional<CAD::SpatialArc> circle;
        double                         sweep = 0.;
        for (const auto& use : body.LoopEdges(face.first_ + i)) {
            auto edge = body.EdgeCurve(use.edge_);
            if (!edge) {
                return {};
            }
            if (edge->Kind() == CAD::EdgeKind::LINE) {
                ring.push_back(plane->Local(shell.vertices_.at(use.vertex_)));
                continue;
            }
            auto arc = edge->Circle();
            if (!arc || glm::length(glm::cross(arc->axis_, plane->normal_)) > 1.e-8) {
                return {};
            }
            if (circle && (glm::distance(circle->center_, arc->center_) > 1.e-7 ||
                           std::abs(circle->radius_ - arc->radius_) > 1.e-7)) {
                return swept();
            }
            circle = arc;
            sweep += std::abs(arc->end_ - arc->start_);
        }
        if (circle) {
            if (!ring.empty() || std::abs(sweep - 2. * std::numbers::pi) > 1.e-7) {
                return swept();
            }
            if (i) {
                holes.push_back(*circle);
            } else {
                disk = circle;
            }
        } else if (!i) {
            region.outer_ = std::move(ring);
        } else {
            region.holes_.push_back(std::move(ring));
        }
    }
    if (op.extrude_draft_) {
        if (disk && face.size_ == 1)
            return DraftedDisk(disk->center_, disk->radius_, *plane, op);
        return swept();
    }
    auto frame = [&](const CAD::SpatialArc& arc, double offset) {
        return CAD::PlaneForm{arc.center_ + offset * plane->normal_, plane->u_, plane->v_};
    };
    if (oblique) {
        if (disk || !holes.empty()) return swept();
        return CAD::Extrude(region, height * direction);
    }
    if (disk) {
        if (!region.holes_.empty()) {
            return swept();
        }
        if (holes.empty()) {
            return CAD::Cylinder(disk->radius_, height, frame(*disk, low));
        }
        if (holes.size() == 1 && glm::distance(disk->center_, holes[0].center_) < 1.e-7) {
            return CAD::Tube(disk->radius_, holes[0].radius_, height, frame(*disk, low));
        }
        return swept();
    }
    auto result = CAD::Extrude(region, height);
    for (const auto& hole : holes) {
        if (!result) {
            return {};
        }
        auto drill = CAD::Cylinder(hole.radius_, height * 3., frame(hole, low - height));
        if (!drill) {
            return {};
        }
        auto cut = CAD::Boolean(result, drill, CAD::BoolOp::CUT);
        if (!cut || cut->size() != 1 || !(cut->front().Volume() < result.Volume())) {
            return {};
        }
        result = std::move(cut->front());
    }
    return result;
}

// For an exact prism the axial stretch is affine. Apply it in homogeneous
// coordinates to every shared trim, keeping the circular walls analytic.
CAD::Body StretchPrism(
    const CAD::Body&   body,
    uint32_t           cap,
    const SketchPlane& frame,
    double             depth,
    double             distance) {
    const auto& shell   = body.Shell();
    const auto& g       = *shell.geometry_;
    const auto& n       = frame.normal_;
    const auto  fixed   = frame.origin_ - depth * n;
    auto        stretch = [&](Point p, double weight = 1.) {
        return p + n * (distance / depth * glm::dot(n, p - weight * fixed));
    };
    auto points = shell.vertices_;
    for (auto& point : points) {
        point = stretch(point);
    }
    std::vector<CAD::TrimmedFace> faces;
    std::vector<CAD::CurveEdge>   curves;
    for (uint32_t i = 0; i < shell.faces_.size(); ++i) {
        auto& face        = faces.emplace_back();
        face.surface_     = g.surfaces_[i];
        face.reversed_    = g.reversed_[i];
        face.uncertainty_ = g.uncertainty_;
        if (i == cap) {
            auto plane = std::get<CAD::PlaneForm>(*face.surface_.Form());
            plane.origin_ += n * distance;
            face.surface_ = CAD::Surface::Plane(plane);
        } else if (auto cylinder = face.surface_.CylinderSupport()) {
            auto wall    = *cylinder;
            wall.origin_ = stretch(wall.origin_);
            wall.height_ *= (depth + distance) / depth;
            if (face.surface_.ControlNet()) {
                const auto ranges = face.surface_.Domain().range_;
                if (!ranges[0] || !ranges[1]) {
                    return {};
                }
                face.surface_ = CAD::Surface::CylinderPatch(
                    {wall.origin_, wall.x_, glm::cross(wall.z_, wall.x_)},
                    wall.radius_,
                    *ranges[0],
                    *ranges[1] * ((depth + distance) / depth));
            } else {
                face.surface_ = CAD::Surface::Axial(wall);
            }
        }
        for (const auto& loop : body.FaceLoops(i)) {
            auto& ring = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
            for (uint32_t k = 0; k < loop.size_; ++k) {
                const auto& use = shell.uses_[loop.first_ + k];
                ring.push_back(use.vertex_);
                face.edge_ids_.push_back(use.edge_ + 1);
            }
        }
    }
    for (uint32_t i = 0; i < shell.edges_.size(); ++i) {
        if (const auto& curve = g.curves_[i]) {
            std::vector<glm::dvec4> controls;
            for (auto p : curve->Controls()) {
                controls.emplace_back(stretch(Point(p), p.w), p.w);
            }
            auto moved = CAD::Curve::Create(curve->Space(), controls);
            if (!moved) {
                return {};
            }
            const auto pair = shell.edges_[i];
            glm::uvec2 ends(shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_);
            auto       start = moved->Point(moved->Space().Range().x);
            if (!start) {
                return {};
            }
            if (glm::distance(*start, points[ends.x]) > glm::distance(*start, points[ends.y])) {
                std::swap(ends.x, ends.y);
            }
            curves.push_back({ends, *moved, i + 1});
        }
    }
    return CAD::Body::FromPatches(points, faces, curves);
}

// OffsetFaces currently refuses non-axisymmetric curved shells. An exact
// prism has two planar ends and every wall is parallel to the same sweep.
// Reject steps, cones and pockets instead of extruding only the visible cap.
CAD::Body PushPrismCap(const CAD::Body& body, const SurfaceOperation& op) {
    if (op.ids_.size() != 1 || !body.Shell().geometry_) {
        return {};
    }
    const auto id  = op.ids_.front();
    auto       cap = FacePlane(body, id);
    if (!cap) {
        return {};
    }
    const auto& normal   = cap->normal_;
    const auto& supports = body.Shell().geometry_->surfaces_;
    if (supports.size() != body.Counts().faces_) {
        return {};
    }
    double depth = 0.;
    for (uint32_t i = 0; i < supports.size(); ++i) {
        if (i == id) {
            continue;
        }
        const auto& surface = supports[i];
        if (auto wall = surface.CylinderSupport()) {
            if (glm::length(glm::cross(wall->z_, normal)) > 1.e-9) {
                return {};
            }
            continue;
        }
        if (!std::get_if<CAD::PlaneForm>(surface.Form())) {
            return {};
        }
        const auto& face = body.Shell().faces_[i].plane_;
        const Point n    = glm::normalize(glm::cross(face.du_, face.dv_));
        const auto  dot  = glm::dot(normal, n);
        if (std::abs(dot) < 1.e-9) {
            continue;
        }
        if (depth != 0. || dot >= 0. || glm::length(glm::cross(n, normal)) > 1.e-9) {
            return {};
        }
        depth = glm::dot(cap->origin_ - face.origin_, normal);
        if (!(depth > 1.e-8)) {
            return {};
        }
    }
    if (!(depth > 0. && depth + op.amount_ > 1.e-8)) {
        return {};
    }
    const auto area = body.Volume() / depth;
    if (auto measured = body.FaceArea(id); measured && std::abs(*measured - area) > 1.e-7 * area) {
        return {};
    }
    auto         result   = StretchPrism(body, id, *cap, depth, op.amount_);
    const double expected = area * (depth + op.amount_);
    if (!result || !result.Shell().IsClosedManifold() ||
        !(std::abs(result.Volume() - expected) < 1.e-7 * expected) ||
        !(glm::distance(result.Centroid(), body.Centroid() + .5 * op.amount_ * normal) <
          1.e-7 * std::max(1., depth))) {
        return {};
    }
    return result;
}

std::optional<Bodies>
CombineBodies(const SurfaceOperation& op, std::span<const CAD::Body> bodies, bool replay) {
    using B = CAD::BoolOp;
    if (op.tool_ == Tool::UNION) {
        if (bodies.size() == 2) {
            return CAD::Boolean(bodies[0], bodies[1], B::UNION);
        }
        return CAD::UnionAll(bodies);
    }
    auto merge = [](auto group) -> std::optional<Bodies> {
        if (group.size() == 1) {
            return Bodies{group.front()};
        }
        return CAD::UnionAll(group);
    };
    auto tools = merge(bodies.subspan(op.targets_));
    if (!tools) {
        return {};
    }
    Bodies result;
    // The merged tools have disjoint interiors. Common volumes can be collected
    // independently. A cut must carry every disconnected fragment to the next tool.
    std::vector<bool> hit(tools->size());
    auto subtract = [&](const CAD::Body& solid, const Bodies& cutters, bool checkTools) {
        Bodies pieces{solid};
        for (size_t index = 0; index < cutters.size(); ++index) {
            const auto& tool = cutters[index];
            Bodies      next;
            double      removed = 0.;
            for (const auto& piece : pieces) {
                auto cut = CAD::Boolean(piece, tool, B::CUT);
                if (!cut) {
                    return false;
                }
                removed += piece.Volume();
                for (const auto& part : *cut) {
                    removed -= part.Volume();
                }
                next.insert(next.end(), cut->begin(), cut->end());
            }
            if (checkTools && removed > 1.e-12 * solid.Volume()) {
                hit[index] = true;
            }
            pieces = std::move(next);
        }
        result.insert(result.end(), pieces.begin(), pieces.end());
        return true;
    };
    for (const auto& target : bodies.first(op.targets_)) {
        if (op.tool_ == Tool::CUT && !subtract(target, *tools, true)) {
            return {};
        }
        if (op.tool_ == Tool::INTERSECT || op.slice_) {
            for (const auto& tool : *tools) {
                auto shared = CAD::Boolean(target, tool, B::INTERSECT);
                if (!shared) {
                    return {};
                }
                result.insert(result.end(), shared->begin(), shared->end());
            }
        }
    }
    // A miss is not a successful subtraction. Otherwise committing a preview
    // can silently delete a disjoint cutter. Old saved logs retain their ids.
    if (op.tool_ == Tool::CUT && !replay && std::ranges::find(hit, false) != hit.end()) {
        return {};
    }
    if (op.slice_) {
        auto targets = merge(bodies.first(op.targets_));
        if (!targets) {
            return {};
        }
        for (const auto& tool : *tools) {
            if (!subtract(tool, *targets, false)) {
                return {};
            }
        }
    }
    return result;
}

glm::dmat4 Motion(const SurfaceOperation& op, Point center, Point axis) {
    glm::dmat4 identity(1.);
    if (op.tool_ == Tool::MOVE) {
        return glm::translate(identity, axis * op.amount_);
    }
    auto map = glm::translate(identity, center);
    map      = op.tool_ == Tool::ROTATE ? glm::rotate(map, glm::radians(op.amount_), axis)
                                        : glm::scale(map, Point(op.amount_));
    return glm::translate(map, -center);
}

CAD::Surface Patch(const CAD::Surface& surface, const SurfaceOperation& op, Point axis) {
    auto net = *surface.ControlNet();
    if (op.domain_ == Domain::POINT) {
        if (op.tool_ != Tool::MOVE && op.tool_ != Tool::WEIGHT) {
            return {};
        }
        for (auto i : op.ids_) {
            auto& p = net.controls_.at(i);
            if (op.tool_ == Tool::WEIGHT) {
                if (op.amount_ < .001 || op.amount_ > 100) {
                    return {};
                }
                p *= op.amount_ / p.w;
            } else {
                p += glm::dvec4(axis * (op.amount_ * p.w), 0.);
            }
        }
    } else {
        if ((op.domain_ != Domain::FACE && op.domain_ != Domain::BODY) || op.ids_.size() != 1) {
            return {};
        }
        if (op.tool_ == Tool::DEGREE_U || op.tool_ == Tool::DEGREE_V) {
            unsigned axis = op.tool_ == Tool::DEGREE_V;
            return surface.ElevateDegree(axis, net.basis_[axis].Degree() + 1);
        }
        if (op.tool_ == Tool::REVERSE) {
            return surface.Reversed(0);
        }
        if (op.tool_ == Tool::INSERT_U || op.tool_ == Tool::INSERT_V) {
            int  d     = op.tool_ == Tool::INSERT_V;
            auto range = net.basis_[d].Range();
            if (op.amount_ <= 0. || op.amount_ >= 100.) {
                return {};
            }
            return surface.Insert(d, std::lerp(range.x, range.y, op.amount_ * .01));
        }
        if (op.tool_ != Tool::MOVE && op.tool_ != Tool::ROTATE && op.tool_ != Tool::SCALE) {
            return {};
        }
        Point center(0.);
        for (auto p : net.controls_) {
            center += Point(p) / p.w;
        }
        const auto map = Motion(op, center / double(net.controls_.size()), axis);
        for (auto& p : net.controls_) {
            p = map * p;
        }
    }
    return CAD::Surface::Nurbs(std::move(net));
}

CAD::Body SolidEdit(const CAD::Body& body, const SurfaceOperation& op, Point axis) {
    const auto                value = op.amount_;
    const std::vector<size_t> ids(op.ids_.begin(), op.ids_.end());
    const auto                counts = body.Counts();
    const auto                limit  = op.domain_ == Domain::FACE   ? counts.faces_
                                       : op.domain_ == Domain::EDGE ? counts.edges_
                                                                    : counts.vertices_;
    if (op.domain_ != Domain::BODY && *std::ranges::max_element(ids) >= limit) {
        return {};
    }
    if (op.domain_ == Domain::EDGE) {
        if ((op.tool_ == Tool::VARIABLE || op.tool_ == Tool::CONIC ||
             op.tool_ == Tool::ASYMMETRIC || op.tool_ == Tool::ANGLED) &&
            value > 0 && op.secondary_ > 0) {
            auto held = CAD::HeldKernel::Hold(body);
            if (!held) {
                return {};
            }
            std::vector<Point> picks;
            for (auto i : ids) {
                const auto point = body.Shell().EdgePoint(i, .5);
                if (!point) {
                    return {};
                }
                picks.push_back(*point);
            }
            if (op.tool_ == Tool::CONIC) {
                auto result =
                    CAD::HeldKernel::FilletTwoDistances(*held, picks, {value, op.secondary_});
                return result ? result->Native() : CAD::Body{};
            }
            if (op.tool_ != Tool::VARIABLE) {
                const bool angle = op.tool_ == Tool::ANGLED;
                if (angle && op.secondary_ >= 90.) {
                    return {};
                }
                auto result = CAD::HeldKernel::ChamferSides(
                    *held,
                    picks,
                    value,
                    angle ? CAD::BlendKind::ANGLE : CAD::BlendKind::DISTANCES,
                    angle ? glm::radians(op.secondary_) : op.secondary_);
                if (result) {
                    return result->Native();
                }
            } else if (ids.size() == 1) {
                auto law = CAD::RadiusSpline::Through(
                    std::array{glm::dvec2(0., value), glm::dvec2(1., op.secondary_)});
                if (!law) {
                    return {};
                }
                auto start  = body.Shell().EdgePoint(ids[0], 0.).value();
                auto result = CAD::HeldKernel::FilletVariable(*held, picks.front(), start, *law);
                if (result) {
                    return result->Native();
                }
            }
            return {};
        }
        if ((op.tool_ == Tool::G2 || op.tool_ == Tool::CHORD) && value > 0) {
            std::vector<Point> picks;
            for (auto i : ids) {
                picks.push_back(body.Shell().EdgePoint(i, .5).value());
            }
            auto held = CAD::HeldKernel::Hold(body);
            if (held) {
                auto rounded = op.tool_ == Tool::CHORD
                                   ? CAD::HeldKernel::FilletChord(*held, picks, value)
                                   : CAD::HeldKernel::FilletG2(*held, picks, value);
                if (rounded) {
                    return rounded->Native();
                }
            }
        }
    } else if (op.domain_ == Domain::FACE) {
        if (op.tool_ == Tool::DRAFT && std::abs(value) < 90.) {
            return CAD::Draft(body, ids, body.Centroid(), axis, axis, glm::radians(value));
        }
        if (op.tool_ == Tool::PUSH) {
            return CAD::OffsetFaces(body, ids, value);
        }
        if (op.tool_ == Tool::SHELL) {
            return CAD::Shell(body, ids, value);
        }
        if (ids.size() == 1 && op.tool_ == Tool::MOVE) {
            return CAD::TransformFace(body, ids.front(), axis * value, {}, axis, 0.);
        }
        if (ids.size() == 1 && op.tool_ == Tool::ROTATE) {
            return CAD::TransformFace(
                body, ids.front(), {}, body.Centroid(), axis, glm::radians(value));
        }
    } else if (op.domain_ == Domain::POINT && op.tool_ == Tool::CORNER && value > 0) {
        std::vector<Point> corners;
        for (auto i : ids) {
            corners.push_back(body.Shell().vertices_.at(i));
        }
        return CAD::ChamferVertices(body, corners, Point(value));
    } else if (
        op.domain_ == Domain::BODY && ids.size() == 1 &&
        (op.tool_ == Tool::MOVE || op.tool_ == Tool::ROTATE || op.tool_ == Tool::SCALE)) {
        if (auto held = CAD::HeldKernel::Hold(body)) {
            auto placed = held->Transformed(Motion(op, body.Centroid(), axis));
            if (placed) {
                return placed->Native();
            }
        }
    }
    return {};
}
}

namespace {
CAD::PlaneForm Frame(Point center, int axis) {
    Point u(0.), v(0.);
    u[(axis + 1) % 3] = v[(axis + 2) % 3] = 1.;
    return {center, u, v};
}

// Place additional geometry just beyond the selected piece so its handles remain accessible.
std::optional<Point> Placement(const Shape& anchor, const SurfaceOperation& op) {
    const auto size = op.amount_;
    if (size <= 0) {
        return {};
    }
    Point low(1.e300), high(-1.e300);
    if (auto body = std::get_if<CAD::Body>(&anchor)) {
        auto box = body->Bounds();
        if (!box) {
            return {};
        }
        std::tie(low, high) = *box;
    } else if (auto patch = std::get_if<CAD::Surface>(&anchor)) {
        for (auto p : patch->ControlNet()->controls_) {
            low  = glm::min(low, Point(p) / p.w);
            high = glm::max(high, Point(p) / p.w);
        }
    } else {
        const auto& disk = std::get<CAD::CircularSheet>(anchor);
        low              = disk.plane_.origin_ - disk.radius_;
        high             = disk.plane_.origin_ + disk.radius_;
    }
    Point center     = (low + high) * .5;
    center[op.axis_] = high[op.axis_] + size * SurfaceOperation::kPlacementScale;
    return center;
}

std::optional<Shape> CreateShape(Point center, const SurfaceOperation& op, Point axis) {
    const auto size = op.amount_;
    if (size <= 0) return {};
    auto plane = Frame(center, op.axis_);
    if (op.tool_ == Tool::DISK) {
        return CAD::CircularSheet{plane, size * .5};
    }
    if (op.tool_ == Tool::PATCH) {
        std::vector<Point> grid;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                grid.push_back(
                    center + (plane.du_ * double(x) + plane.dv_ * double(y)) * (size * .5));
            }
        }
        auto patch = CAD::Bezier(3, 3, grid);
        if (!patch) {
            return {};
        }
        return patch;
    }
    plane.origin_ -= axis * (size * .5);
    CAD::Body body;
    switch (op.tool_) {
    case Tool::BOX:      body = CAD::Box(Point(size), center - size * .5); break;
    case Tool::BALL:     body = CAD::Ball(center, size * .5); break;
    case Tool::CYLINDER: body = CAD::Cylinder(size * .5, size, plane); break;
    case Tool::TUBE:     body = CAD::Tube(size * .5, size * .4, size, plane); break;
    default:             return {};
    }
    if (!body) {
        return {};
    }
    return body;
}

std::optional<CAD::Curve> Profile(const CAD::Body& body, uint32_t id) {
    if (id >= body.Counts().edges_) {
        return {};
    }
    auto edge = body.EdgeCurve(id);
    if (!edge) {
        return {};
    }
    if (auto spline = edge->Exact().Parameters()) {
        return *spline;
    }
    if (edge->Kind() != CAD::EdgeKind::LINE) {
        return {};
    }
    auto range = edge->Interval();
    return CAD::Curve::FromEuclidean(
        CAD::Basis::Uniform(1, 2).value(),
        {glm::dvec4(edge->Point(range.x).value(), 1.),
         glm::dvec4(edge->Point(range.y).value(), 1.)});
}

CAD::Surface FromEdges(const CAD::Body& body, const SurfaceOperation& op, Point axis) {
    auto first = Profile(body, op.ids_[0]);
    if (!first) {
        return {};
    }
    if (op.ids_.size() == 1) {
        if (op.tool_ == Tool::EXTRUDE) {
            return CAD::Extrude(*first, axis * op.amount_);
        }
        if (op.tool_ == Tool::REVOLVE) {
            return CAD::Surface::RevolveNurbs(*first, body.Centroid(), axis, op.amount_);
        }
    } else if (op.ids_.size() == 2) {
        auto second = Profile(body, op.ids_[1]);
        if (!second) {
            return {};
        }
        if (op.tool_ == Tool::SWEEP) {
            return CAD::SweepSurface(*first, *second);
        }
        if (op.tool_ == Tool::RULED) {
            const auto& shell = body.Shell();
            auto        a     = shell.EdgePoint(op.ids_[0], 0.).value();
            auto        b     = shell.EdgePoint(op.ids_[1], 0.).value();
            auto        c     = shell.EdgePoint(op.ids_[1], 1.).value();
            if (glm::distance(a, c) < glm::distance(a, b)) {
                *second = second->Reversed();
            }
            return CAD::Ruled(*first, *second);
        }
    }
    return {};
}
}

std::vector<uint32_t> ConvertSurfaceSelection(
    const SurfaceModel&     model,
    const SurfaceOperation& selection,
    Domain                  target) {
    const auto  index = selection.piece_;
    const auto  from  = selection.domain_;
    const auto& ids   = selection.ids_;
    if (!model.exact_ || index >= model.pieces_.size() || index >= model.exact_->shapes_.size() ||
        ids.empty() || from == Domain::AUTO || target == Domain::AUTO || selection.CurveEdit() ||
        selection.plane_ || (from == Domain::BODY && (ids.size() != 1 || ids[0] != index))) {
        return {};
    }
    const auto& piece = model.pieces_[index];
    auto        count = [&](Domain d) -> size_t {
        switch (d) {
        case Domain::BODY:  return model.pieces_.size();
        case Domain::FACE:  return piece.faces_;
        case Domain::EDGE:  return piece.edges_.size();
        case Domain::POINT: return piece.points_.size();
        default:            return 0;
        }
    };
    if (std::ranges::any_of(ids, [&](auto i) { return i >= count(from); })) {
        return {};
    }
    if (from == target) {
        return ids;
    }
    if (target == Domain::BODY) {
        return {index};
    }
    // A solid's corner vertices are not spline control points.
    if (target == Domain::POINT && !piece.columns_) {
        return {};
    }
    if (from == Domain::BODY ||
        (piece.columns_ && (from == Domain::FACE || from == Domain::POINT))) {
        std::vector<uint32_t> result(count(target));
        std::iota(result.begin(), result.end(), 0u);
        if (target == Domain::EDGE) {
            std::erase_if(result, [&](auto id) { return !piece.PickableEdge(id); });
        }
        return result;
    }
    auto body = std::get_if<CAD::Body>(&model.exact_->shapes_[index]);
    if (!body) {
        return {};
    }
    std::vector<bool> chosen(count(from));
    for (auto id : ids) {
        chosen[id] = true;
    }
    std::vector<bool> included(count(target));
    for (uint32_t face = 0; face < piece.faces_; ++face) {
        if (from == Domain::FACE && !chosen[face]) {
            continue;
        }
        for (auto use : body->FaceEdges(face)) {
            if (from == Domain::FACE && target == Domain::EDGE) {
                // A shared edge cancels, including a seam used twice in the same face.
                included[use.edge_] = !included[use.edge_];
            } else if (from == Domain::EDGE && target == Domain::FACE && chosen[use.edge_]) {
                included[face] = true;
            } else if (from == Domain::POINT && chosen[use.vertex_]) {
                if (target == Domain::FACE) {
                    included[face] = true;
                }
                if (target == Domain::EDGE) {
                    included[use.edge_] = true;
                }
            }
        }
    }
    std::vector<uint32_t> result;
    for (uint32_t i = 0; i < included.size(); ++i) {
        if (included[i] && (target != Domain::EDGE || piece.PickableEdge(i))) {
            result.push_back(i);
        }
    }
    return result;
}

std::vector<uint32_t> TangentEdges(const SurfaceModel& model, const SurfaceOperation& op) {
    if (!model.exact_ || op.domain_ != Domain::EDGE || op.piece_ >= model.exact_->shapes_.size()) {
        return {};
    }
    auto body = std::get_if<CAD::Body>(&model.exact_->shapes_[op.piece_]);
    if (!body) {
        return {};
    }
    if (op.piece_ >= model.pieces_.size() || op.ids_.empty() || op.ids_.size() > 65536) {
        return {};
    }
    const auto& piece = model.pieces_[op.piece_];
    if (std::ranges::any_of(op.ids_, [&](auto id) { return !piece.PickableEdge(id); })) {
        return {};
    }
    auto held = CAD::HeldKernel::Hold(*body);
    if (!held) {
        return {};
    }
    auto chain = held->EdgeChain(std::vector<size_t>(op.ids_.begin(), op.ids_.end()));
    if (!chain || chain->size() > 65536) {
        return {};
    }
    std::vector<uint32_t> result;
    for (auto id : *chain) {
        if (piece.PickableEdge(id)) {
            result.push_back(id);
        }
    }
    return result;
}

std::vector<uint32_t> SurfaceOperation::RetainedTools() const {
    if (!Boolean() || !keep_ || !targets_ || targets_ >= ids_.size()) {
        return {};
    }
    const auto            firstTool = ids_.begin() + targets_;
    std::vector<uint32_t> removed(ids_.begin() + 1, firstTool);
    std::vector<uint32_t> kept(firstTool, ids_.end());
    std::ranges::sort(removed);
    std::ranges::sort(kept);
    size_t offset = 0;
    for (auto& id : kept) {
        while (offset < removed.size() && removed[offset] < id) {
            ++offset;
        }
        id -= offset;
    }
    return kept;
}

bool ExactGeometry::Apply(const SurfaceOperation& op, bool replay) {
    rebuild_report_.reset();
    if (op.rebuild_.has_value() != (op.tool_ == Tool::REBUILD_CURVE)) return false;
    if (op.extrude_wall_ && (!op.SolidExtrude() || op.tool_ != Tool::EXTRUDE ||
        !std::isfinite(op.extrude_wall_))) return false;
    if (op.extrude_draft_ && (!op.SolidExtrude() || op.tool_ != Tool::EXTRUDE ||
        !(std::abs(op.extrude_draft_) <= 89.999))) return false;
    if (op.extrude_axis_ && (!op.TwoSided() || op.tool_ != Tool::EXTRUDE ||
        !(std::abs(glm::length(*op.extrude_axis_) - 1.) < 1.e-10))) return false;
    if (op.FromCurve() &&
        (op.source_ > ExtrudeSource::PROFILE || op.tool_ != Tool::EXTRUDE ||
         op.domain_ != Domain::AUTO || op.ids_.size() != 1 || op.profile_ || op.piece_ != 0)) {
        return false;
    }
    if ((op.flip_arc_ && !CanFlipArc(op.tool_)) || (op.tilt_circle_ && !CanTiltCircle(op.tool_))) {
        return false;
    }
    if (!op.depths_.empty() && (op.depths_.size() != op.path_.size() || op.knife_ ||
                                (op.tool_ != Tool::LINE && !CircularTool(op.tool_) &&
                                 (op.tool_ != Tool::SPLINE || op.spline_ == SplineMode::LEGACY)))) {
        return false;
    }
    if (op.knife_ && (op.plane_ || (op.tool_ != Tool::LINE && op.tool_ != Tool::SPLINE) ||
                      op.path_.size() < 2)) {
        return false;
    }
    if (op.spline_ != SplineMode::LEGACY &&
        !(op.tool_ == Tool::SPIRAL && op.spline_ == SplineMode::NATURAL) &&
        (op.tool_ != Tool::SPLINE || op.spline_ > SplineMode::CENTRIPETAL)) {
        return false;
    }
    if (op.bridge_ && (op.tool_ != Tool::BRIDGE || op.amount_ != 0 || !op.bridge_->Valid())) {
        return false;
    }
    if (op.plane_ &&
        (!(op.Sketch() || op.Stroke()) || op.domain_ != Domain::AUTO || !op.ids_.empty() ||
         !op.plane_->Valid() || !(glm::distance(op.plane_->origin_, origin_) <= 1.e7))) {
        return false;
    }
    if (op.sides_ < 3 || op.sides_ > 128 || (!op.Stroke() && !op.path_.empty()) ||
        (!op.Boolean() && (op.keep_ || op.targets_ != 1)) || (op.slice_ && op.tool_ != Tool::CUT) ||
        !std::isfinite(op.pitch_) || std::abs(op.pitch_) > 1e6 ||
        (!op.Array() && (op.rows_ != 1 || op.extent_ || op.pitch_ != 0.)) ||
        (op.tool_ != Tool::HEXAGON && op.sides_ != 6)) {
        return false;
    }
    if (op.pole_.has_value() != (op.tool_ == Tool::MOVE_POLE)) {
        return false;
    }
    if (op.cut_) {
        return op.tool_ == Tool::SLICE && !op.profile_ && op.axis_ == 2 && op.amount_ == 0. &&
               op.secondary_ == 0. && Cut(op);
    }
    if (op.Stroke() || op.CurveEdit() || op.pole_) {
        drawing_.reset();
        return EditCurve(op);
    }
    const bool freeSketch = op.plane_ && op.Sketch() && op.piece_ == 0;
    const bool primitive = op.domain_ == Domain::BODY && op.ids_.size() == 1 && op.Primitive();
    const bool first = primitive && shapes_.empty() && op.piece_ == 0;
    if ((!op.FromCurve() && !freeSketch && !first && op.piece_ >= shapes_.size()) ||
        (!op.plane_ && op.ids_.empty()) || op.ids_.size() > 65536 ||
        op.axis_ < 0 || op.axis_ > 2 || !std::isfinite(op.secondary_) ||
        std::abs(op.secondary_) > 1.e6 || (!op.Paired() && op.secondary_ != 0.) ||
        !std::isfinite(op.amount_) || !op.HasExtent() || std::abs(op.amount_) > 1.e6 ||
        (op.tool_ == Tool::SCALE && op.amount_ <= 0) ||
        (op.domain_ == Domain::BODY && op.ids_.front() != op.piece_)) {
        return false;
    }
    if (op.FromCurve()) {
        return op.source_ == ExtrudeSource::PROFILE ? ExtrudeRegion(op) : ExtrudeCurve(op);
    }
    if (op.Sketch()) {
        return ExtrudeProfile(op);
    }
    if (op.profile_) {
        return false;
    }
    auto sorted = op.ids_;
    std::ranges::sort(sorted);
    if (std::ranges::adjacent_find(sorted) != sorted.end()) {
        return false;
    }
    Point axis(0.);
    axis[op.axis_] = 1.;
    if (primitive) {
        auto center = first ? std::optional<Point>(origin_) : Placement(shapes_[op.piece_], op);
        if (!center) return false;
        auto shape = CreateShape(*center, op, axis);
        if (!shape) return false;
        shapes_.push_back(std::move(*shape));
        return true;
    }
    auto& target = shapes_[op.piece_];
    if (op.domain_ == Domain::BODY && op.ids_.size() == 1) {
        if (op.tool_ == Tool::DELETE_PIECE && shapes_.size() > 1) {
            shapes_.erase(shapes_.begin() + op.piece_);
            return true;
        }
        if (op.tool_ == Tool::COPY) {
            auto move  = op;
            move.tool_ = Tool::MOVE;
            if (auto disk = std::get_if<CAD::CircularSheet>(&target)) {
                auto copy = *disk;
                copy.plane_.origin_ += axis * op.amount_;
                shapes_.emplace_back(copy);
            } else if (auto solid = std::get_if<CAD::Body>(&target)) {
                auto copy = SolidEdit(*solid, move, axis);
                if (!copy) {
                    return false;
                }
                shapes_.emplace_back(copy);
            } else {
                auto copy = Patch(std::get<CAD::Surface>(target), move, axis);
                if (!copy) {
                    return false;
                }
                shapes_.emplace_back(copy);
            }
            return true;
        }
    }
    if (op.domain_ == Domain::FACE && !std::holds_alternative<CAD::Body>(target) &&
        (op.ids_.size() != 1 || op.ids_[0] != 0)) {
        return false;
    }
    if (auto body = std::get_if<CAD::Body>(&target)) {
        if (op.FaceExtrude()) {
            auto prism = FacePrism(*body, op);
            if (prism && op.extrude_wall_) {
                auto plane = FacePlane(*body, op.ids_.front());
                if (!plane) return false;
                prism = ExtrusionWall(prism, plane->normal_, op.extrude_wall_);
            }
            if (!prism) return false;
            shapes_.emplace_back(std::move(prism));
            return true;
        }
        if (op.domain_ == Domain::EDGE && op.tool_ >= Tool::EXTRUDE && op.tool_ <= Tool::SWEEP) {
            auto sheet = FromEdges(*body, op, axis);
            if (!sheet || !sheet.ControlNet()) {
                return false;
            }
            shapes_.emplace_back(sheet);
            return true;
        }
        if (op.domain_ == Domain::BODY && op.ids_.size() == 1) {
            const auto center = body->Centroid();
            if (op.Array()) {
                if (op.secondary_ < 2 || op.secondary_ > 64 ||
                    std::floor(op.secondary_) != op.secondary_) {
                    return false;
                }
                auto held = CAD::HeldKernel::Hold(*body);
                if (!held) {
                    return false;
                }
                if (op.rows_ < 1 || op.rows_ > 64 || op.rows_ * op.secondary_ > 256 ||
                    (op.rows_ > 1 && op.pitch_ == 0.)) {
                    return false;
                }
                const bool linear = op.tool_ == Tool::LINEAR_ARRAY;
                double     step   = op.amount_;
                if (op.extent_) {
                    step /= op.secondary_ - ((!linear && std::abs(step) == 360.) ? 0. : 1.);
                }
                if (!linear && std::abs(step) * (op.secondary_ - 1.) >= 360.) {
                    return false;
                }
                Point other(0.);
                other[linear ? (op.axis_ + 1) % 3 : op.axis_] = 1.;
                for (int row = 0; row < op.rows_; ++row) {
                    for (int i = row ? 0 : 1; i < int(op.secondary_); ++i) {
                        // A radial pattern revolves about the part origin, not the selected body's
                        // pivot.
                        auto pose = glm::translate(glm::dmat4(1.), other * (row * op.pitch_));
                        if (linear) {
                            pose = glm::translate(pose, axis * (i * step));
                        } else {
                            pose = glm::translate(pose, origin_);
                            pose = glm::rotate(pose, glm::radians(i * step), axis);
                            pose = glm::translate(pose, -origin_);
                        }
                        auto placed = held->Transformed(pose);
                        if (!placed) {
                            return false;
                        }
                        shapes_.emplace_back(placed->Native());
                    }
                }
                return true;
            }
            if (op.tool_ == Tool::MIRROR) {
                auto held = CAD::HeldKernel::Hold(*body);
                if (!held) {
                    return false;
                }
                auto transform                = glm::dmat4(1.);
                transform[op.axis_][op.axis_] = -1.;
                transform[3][op.axis_]        = 2. * (center[op.axis_] + op.amount_);
                auto copy                     = held->Transformed(transform);
                if (!copy) {
                    return false;
                }
                shapes_.emplace_back(copy->Native());
                return true;
            }
            if (op.tool_ == Tool::SLICE) {
                return Slice(op.piece_, Frame(center + axis * op.amount_, op.axis_));
            }
            if (op.tool_ == Tool::BORE && op.amount_ > 0) {
                auto bounds = body->Bounds();
                if (!bounds) {
                    return false;
                }
                double reach = glm::length(bounds->second - bounds->first);
                auto   drill =
                    CAD::Cylinder(op.amount_, reach * 2., Frame(center - axis * reach, op.axis_));
                if (!drill) {
                    return false;
                }
                auto cut = CAD::Boolean(*body, drill, CAD::BoolOp::CUT);
                if (!cut || cut->size() != 1 || cut->front().Volume() >= body->Volume()) {
                    return false;
                }
                target = cut->front();
                return true;
            }
        }
        if (op.Boolean()) {
            if (op.domain_ != Domain::BODY || !op.targets_ || op.targets_ >= op.ids_.size() ||
                sorted.back() >= shapes_.size()) {
                return false;
            }
            std::vector<CAD::Body> operands;
            for (auto id : op.ids_) {
                auto solid = std::get_if<CAD::Body>(&shapes_[id]);
                if (!solid) {
                    return false;
                }
                operands.push_back(*solid);
            }
            auto result = CombineBodies(op, operands, replay);
            if (!result || result->empty()) {
                return false;
            }
            // Don't invalidate source indices or mutate the document on a failed intermediate cut.
            target      = std::move(result->front());
            auto remove = op.ids_;
            if (op.keep_) {
                remove.resize(op.targets_);
            }
            std::ranges::sort(remove, std::greater{});
            for (auto id : remove) {
                if (id != op.piece_) {
                    shapes_.erase(shapes_.begin() + id);
                }
            }
            for (size_t i = 1; i < result->size(); ++i) {
                shapes_.emplace_back(std::move((*result)[i]));
            }
            return true;
        }
        if (op.domain_ == Domain::EDGE && (op.tool_ == Tool::ROUND || op.tool_ == Tool::CHAMFER)) {
            return Blend(*body, op);
        }
        auto next = SolidEdit(*body, op, axis);
        if (!next && op.domain_ == Domain::FACE && op.tool_ == Tool::PUSH) {
            next = PushPrismCap(*body, op);
            if (next && blend_ && RestoreBlendCap(*body, op, next)) {
                return true;
            }
        }
        if (!next) {
            return false;
        }
        target = std::move(next);
    } else if (auto patch = std::get_if<CAD::Surface>(&target)) {
        if (op.domain_ == Domain::FACE &&
            (op.tool_ == Tool::SPLIT_U || op.tool_ == Tool::SPLIT_V)) {
            int  d     = op.tool_ == Tool::SPLIT_V;
            auto range = patch->ControlNet()->basis_[d].Range();
            if (op.amount_ <= 0 || op.amount_ >= 100) {
                return false;
            }
            auto [left, right] = patch->Split(d, std::lerp(range.x, range.y, op.amount_ * .01));
            if (!left || !right) {
                return false;
            }
            target = left;
            shapes_.emplace_back(right);
            return true;
        }
        auto next = Patch(*patch, op, axis);
        if (!next || !next.ControlNet()) {
            return false;
        }
        target = std::move(next);
    } else {
        if (op.domain_ == Domain::BODY && op.ids_.size() == 1 && op.tool_ == Tool::MOVE) {
            std::get<CAD::CircularSheet>(target).plane_.origin_ += axis * op.amount_;
            return true;
        }
        if (op.tool_ != Tool::THICKEN || op.domain_ != Domain::FACE || op.ids_.size() != 1 ||
            op.ids_.front() != 0) {
            return false;
        }
        auto solid = CAD::Thicken(std::get<CAD::CircularSheet>(target), op.amount_);
        if (!solid) {
            return false;
        }
        target = std::move(solid);
    }
    return true;
}
}
