/** @file direct-solid.cc
 * @brief Exact edge blends and complementary plane cuts on immutable Solid bodies.
 */
#include "exact.h"
#include "blend-grip.h"
#include "solid/blend/blend.h"
#include "solid/blend/section.h"
#include <numbers>
#include "solid/construct/extrude.h"
#include "solid/split/split.h"
#include "solid/offset/offset.h"
#include "solid/topo/round-profile.h"
#include "solid/surface/axial.h"
#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::Sr3d::Detail {
std::optional<BlendGrip> BlendGripFrame(const SurfaceModel& source, size_t piece, size_t edge) {
    if (!source.exact_ || piece >= source.exact_->shapes_.size() ||
        piece >= source.pieces_.size() || !source.pieces_[piece].PickableEdge(edge)) {
        return {};
    }
    const auto* body = std::get_if<CAD::Body>(&source.exact_->shapes_[piece]);
    if (!body) return {};
    const auto faces = body->EdgeFaces(edge);
    const auto& planes = source.pieces_[piece].planes_;
    if (!faces || faces->x == faces->y || faces->x >= planes.size() || faces->y >= planes.size() ||
        !planes[faces->x] || !planes[faces->y]) return {};
    const auto axis = planes[faces->x]->normal_ + planes[faces->y]->normal_;
    if (!(glm::length(axis) > 1.e-6)) return {};
    const auto across = planes[faces->x]->normal_ - planes[faces->y]->normal_;
    return BlendGrip{glm::vec3(glm::normalize(axis)), float(.5 * glm::length(across))};
}

std::optional<double>
ChamferParameter(const SurfaceModel& source, const SurfaceOperation& op, SurfaceTool target) {
    using T = SurfaceTool;
    if (op.domain_ != SurfaceDomain::EDGE || op.ids_.empty() ||
        (target != T::ANGLED && target != T::ASYMMETRIC)) {
        return {};
    }
    if (target == op.tool_) {
        return op.secondary_;
    }
    const double distance = std::abs(op.amount_);
    if (!(distance > 0.) || !source.exact_ || op.piece_ >= source.exact_->shapes_.size() ||
        op.piece_ >= source.pieces_.size()) {
        return {};
    }
    const auto* body = std::get_if<CAD::Body>(&source.exact_->shapes_[op.piece_]);
    if (!body) {
        return {};
    }
    const auto&           planes = source.pieces_[op.piece_].planes_;
    std::optional<double> cosine;
    for (auto edge : op.ids_) {
        auto faces = body->EdgeFaces(edge);
        if (!faces || faces->x >= planes.size() || faces->y >= planes.size() || !planes[faces->x] ||
            !planes[faces->y]) {
            return {};
        }
        const double c = glm::dot(planes[faces->x]->normal_, planes[faces->y]->normal_);
        if (std::abs(c) >= 1. - 1.e-12 || (cosine && std::abs(*cosine - c) > 1.e-9)) {
            return {};
        }
        cosine = c;
    }
    constexpr double degree = std::numbers::pi / 180.;
    if (target == T::ASYMMETRIC) {
        if (op.tool_ != T::ANGLED) {
            return distance;
        }
        const auto sides = CAD::Detail::Setbacks(
            {0, CAD::BlendKind::ANGLE, distance, degree * op.secondary_}, -*cosine, true);
        if (!(sides.y > 0. && sides.y <= 1.e6)) {
            return {};
        }
        return sides.y;
    }
    const double other = op.tool_ == T::ASYMMETRIC ? op.secondary_ : distance;
    if (!(other > 0.)) {
        return {};
    }
    const double angle =
        std::atan2(other * std::sqrt(1. - *cosine * *cosine), distance + other * *cosine) / degree;
    if (!(angle > 0. && angle < 90.)) {
        return {};
    }
    return angle;
}

struct BlendSource {
    CAD::Body                   blank_, result_;
    std::vector<CAD::EdgeBlend> edits_;

    bool Matches(const CAD::Body& body) const {
        return &body.Shell() == &result_.Shell();
    }
};

namespace {
using P = glm::dvec3;

// Only remap a surviving straight portion of an original edge. A tangent
// rail alongside it and a freshly cut cap edge must never become a pick.
struct Segment {
    P start_, end_;

    static std::optional<Segment> Read(const CAD::Body& body, size_t id) {
        auto curve = body.EdgeCurve(id);
        if (!curve || curve->Kind() != CAD::EdgeKind::LINE) {
            return {};
        }
        auto a = body.Shell().EdgePoint(id, 0.);
        auto b = body.Shell().EdgePoint(id, 1.);
        if (!a || !b || !(glm::distance(*a, *b) > 1.e-8)) {
            return {};
        }
        return Segment{*a, *b};
    }

    bool Contains(const Segment& other) const {
        const auto d  = end_ - start_;
        auto       on = [&](P p) {
            const auto t = std::clamp(glm::dot(p - start_, d) / glm::dot(d, d), 0., 1.);
            return glm::distance(p, start_ + d * t) < 1.e-7;
        };
        return on(other.start_) && on(other.end_);
    }
};

std::optional<size_t> ParentEdge(const CAD::Body& blank, const Segment& child) {
    std::optional<size_t> match;
    const auto            count = blank.Counts().edges_;
    for (size_t i = 0; i < count; ++i) {
        if (auto e = Segment::Read(blank, i); e && e->Contains(child)) {
            if (match) {
                return {};
            }
            match = i;
        }
    }
    return match;
}

// For an axis-parallel cut, each side of a cylinder is an extrusion of a
// circular segment. Use native arcs even on the side larger than a semicircle.
std::optional<CAD::BodyParts> Longitudinal(const CAD::Body& body, const CAD::PlaneForm& plane) {
    const auto profile = CAD::Detail::ReadCompleteRoundProfile(body);
    if (!profile) {
        return {};
    }
    const auto& wall   = *profile->outer_;
    const auto  normal = glm::cross(plane.du_, plane.dv_);
    if (wall.radius_ != wall.end_radius_ || std::abs(glm::dot(normal, wall.z_)) > 1.e-12) {
        return {};
    }
    const auto   offset = glm::dot(plane.origin_ - wall.origin_, normal);
    const double bore   = profile->inner_ ? profile->inner_->radius_ : 0.;
    if (!(std::abs(offset) < (bore ? bore : wall.radius_))) {
        return {};
    }
    auto side = [&](double sign) -> CAD::Body {
        const auto   n     = normal * sign;
        const double d     = offset * sign;
        const auto   t     = glm::cross(wall.z_, n);
        const auto   chord = wall.origin_ + d * n;
        auto         span  = [&](double radius) { return std::sqrt((radius - d) * (radius + d)); };
        const auto   a     = chord - span(wall.radius_) * t;
        const auto   b     = chord + span(wall.radius_) * t;
        auto         outer = CAD::Curve::Arc(
            wall.origin_, a - wall.origin_, wall.z_, 2. * std::acos(d / wall.radius_));
        if (!outer) {
            return {};
        }
        if (bore) {
            const auto c     = chord + span(bore) * t;
            const auto e     = chord - span(bore) * t;
            auto       first = CAD::Curve::LineChecked(b, c);
            auto       inner =
                CAD::Curve::Arc(wall.origin_, c - wall.origin_, -wall.z_, 2. * std::acos(d / bore));
            auto last = CAD::Curve::LineChecked(e, a);
            if (!first || !inner || !last) {
                return {};
            }
            return CAD::Extrude(std::array{*outer, *first, *inner, *last}, wall.height_ * wall.z_);
        }
        auto line = CAD::Curve::LineChecked(b, a);
        if (!line) {
            return {};
        }
        return CAD::Extrude(std::array{*outer, *line}, wall.height_ * wall.z_);
    };
    auto back = side(-1.), front = side(1.);
    if (!back || !front) {
        return {};
    }
    return CAD::BodyParts{{std::move(back)}, {std::move(front)}};
}

// Reject an invalid candidate before it can displace a valid fallback or
// mutate the source. Bounded cuts must never fall back to an infinite plane.
bool ValidCut(const CAD::Body& body, const CAD::PlaneForm& plane, const CAD::BodyParts& parts) {
    if (parts.back_.empty() || parts.front_.empty()) {
        return false;
    }
    double     volume = 0.;
    P          moment{};
    const auto normal = glm::cross(plane.du_, plane.dv_);
    for (auto* side : {&parts.back_, &parts.front_}) {
        const double sign = side == &parts.front_ ? 1. : -1.;
        for (const auto& fragment : *side) {
            if (!fragment || !fragment.Shell().IsClosedManifold() || !(fragment.Volume() > 0.) ||
                !(sign * glm::dot(normal, fragment.Centroid() - plane.origin_) > 0.)) {
                return false;
            }
            volume += fragment.Volume();
            moment += fragment.Volume() * (fragment.Centroid() - body.Centroid());
        }
    }
    const auto expected = body.Volume();
    if (!(std::abs(volume - expected) <= 1.e-8 * expected &&
          glm::length(moment) <= 1.e-8 * expected * std::sqrt(body.Area()))) {
        return false;
    }
    return true;
}

std::optional<CAD::BodyParts> SectionPair(const CAD::Body& body, const CAD::PlaneForm& plane) {
    if (!body.Shell().geometry_) {
        return {};
    }
    auto back = SectionHalf(body, plane);
    if (!back) {
        return {};
    }
    auto front = SectionHalf(body, {plane.origin_, plane.dv_, plane.du_});
    if (!front) {
        return {};
    }
    return CAD::BodyParts{{std::move(back)}, {std::move(front)}};
}

// Away from a corner transition, a perpendicular cut commutes with a
// constant-radius or constant-distance blend. Split the sharp solid and
// replay just the original edges on each side. Never round the new cut.
std::optional<CAD::BodyParts> CutBlend(const BlendSource& source, const CAD::PlaneForm& plane) {
    const auto  normal = glm::cross(plane.du_, plane.dv_);
    const auto& blank  = source.blank_;
    if (blank.Counts().edges_ > 1024) {
        return {};
    }
    std::vector<Segment> edges;
    for (const auto& edit : source.edits_) {
        auto edge = Segment::Read(blank, edit.edge_);
        if (!edge) {
            return {};
        }
        const auto a = glm::dot(normal, edge->start_ - plane.origin_);
        const auto b = glm::dot(normal, edge->end_ - plane.origin_);
        if (std::min(std::abs(a), std::abs(b)) <= edit.size_) {
            return {};
        }
        if (a * b < 0. &&
            glm::length(glm::cross(normal, glm::normalize(edge->end_ - edge->start_))) > 1.e-10) {
            return {};
        }
        edges.push_back(*edge);
    }
    auto parts = CAD::SplitBody(blank, plane);
    if (!parts) {
        parts = SectionPair(blank, plane);
    }
    if (!parts) {
        return {};
    }
    std::vector<double> covered(edges.size());
    for (auto* side : {&parts->back_, &parts->front_}) {
        for (auto& part : *side) {
            std::vector<CAD::EdgeBlend> edits;
            const auto                  count = part.Counts().edges_;
            for (size_t i = 0; i < count; ++i) {
                auto edge = Segment::Read(part, i);
                if (!edge) {
                    continue;
                }
                for (size_t j = 0; j < edges.size(); ++j) {
                    if (edges[j].Contains(*edge)) {
                        covered[j] += glm::distance(edge->start_, edge->end_);
                        edits.push_back(source.edits_[j]);
                        edits.back().edge_ = i;
                        break;
                    }
                }
            }
            if (!edits.empty()) {
                part = CAD::BlendEdges(part, edits);
                if (!part) {
                    return {};
                }
            }
        }
    }
    for (size_t i = 0; i < edges.size(); ++i) {
        const auto length = glm::distance(edges[i].start_, edges[i].end_);
        if (!(std::abs(covered[i] - length) <= 1.e-8 * length)) {
            return {};
        }
    }
    return parts;
}
}

bool ExactGeometry::Blend(CAD::Body& body, const SurfaceOperation& op) {
    const auto kind = op.tool_ == SurfaceTool::ROUND && op.amount_ > 0. ? CAD::BlendKind::ROUND
                                                                        : CAD::BlendKind::CHAMFER;
    if (op.ids_.empty() || op.ids_.size() > body.Counts().edges_) {
        return false;
    }
    auto source    = std::make_shared<BlendSource>();
    source->blank_ = body;
    for (auto id : op.ids_) {
        if (id >= body.Counts().edges_) {
            return false;
        }
        source->edits_.push_back({id, kind, std::abs(op.amount_)});
    }
    auto result = CAD::BlendEdges(body, source->edits_);
    if (!result && body.Shell().geometry_) {
        if (auto loop = BlendTrims(body, op)) {
            body = std::move(loop);
            blend_.reset();
            return true;
        }
    }
    if (!result && blend_ && blend_->Matches(body) && blend_->blank_.Counts().edges_ <= 1024) {
        source->blank_ = blend_->blank_;
        for (auto& pick : source->edits_) {
            auto edge = Segment::Read(body, pick.edge_);
            if (!edge) {
                return false;
            }
            auto id = ParentEdge(source->blank_, *edge);
            if (!id) {
                return false;
            }
            pick.edge_ = *id;
        }
        source->edits_.insert(source->edits_.begin(), blend_->edits_.begin(), blend_->edits_.end());
        result = CAD::BlendEdges(source->blank_, source->edits_);
    }
    if (!result) {
        return false;
    }
    body = source->result_ = std::move(result);
    blend_                 = std::move(source);
    return true;
}

// Keep a sharp blank for subsequent cuts and blends. Match by geometry,
// since offsetting a face can renumber every edge of the blank.
bool ExactGeometry::RestoreBlendCap(
    CAD::Body&              body,
    const SurfaceOperation& op,
    const CAD::Body&        prism) {
    if (!blend_ || !blend_->Matches(body) || blend_->blank_.Counts().edges_ > 1024) {
        return false;
    }
    const auto cap = FacePlane(body, op.ids_.front());
    if (!cap) {
        return false;
    }
    const auto& blank = blend_->blank_;
    const auto  n     = cap->normal_;
    auto        onCap = [&](P p) { return std::abs(glm::dot(n, p - cap->origin_)) < 1.e-8; };
    std::optional<size_t> match;
    for (uint32_t i = 0; i < blank.Counts().faces_; ++i) {
        auto face = FacePlane(blank, i);
        if (face && glm::distance(n, face->normal_) < 1.e-9 && onCap(face->origin_)) {
            if (match) {
                return false;
            }
            match = i;
        }
    }
    if (!match) {
        return false;
    }
    auto source    = std::make_shared<BlendSource>();
    source->blank_ = CAD::OffsetFaces(blank, std::array<size_t, 1>{*match}, op.amount_);
    if (!source->blank_) {
        return false;
    }
    source->edits_ = blend_->edits_;
    for (auto& edit : source->edits_) {
        auto edge = Segment::Read(blank, edit.edge_);
        if (!edge || onCap(edge->start_) == onCap(edge->end_) ||
            glm::length(glm::cross(edge->end_ - edge->start_, n)) > 1.e-8) {
            return false;
        }
        (onCap(edge->start_) ? edge->start_ : edge->end_) += n * op.amount_;
        auto id = ParentEdge(source->blank_, *edge);
        if (!id || !edge->Contains(*Segment::Read(source->blank_, *id))) {
            return false;
        }
        edit.edge_ = *id;
    }
    auto result = CAD::BlendEdges(source->blank_, source->edits_);
    if (!result || !result.Shell().IsClosedManifold() ||
        !(std::abs(result.Volume() - prism.Volume()) < 1.e-7 * prism.Volume()) ||
        !(glm::distance(result.Centroid(), prism.Centroid()) < 1.e-7)) {
        return false;
    }
    body = source->result_ = std::move(result);
    blend_                 = std::move(source);
    return true;
}

bool ExactGeometry::Slice(
    uint32_t              piece,
    const CAD::PlaneForm& plane,
    const CAD::Body*      bounded,
    uint32_t              face) {
    auto& body = std::get<CAD::Body>(shapes_[piece]);
    auto checked = [&](std::optional<CAD::BodyParts> result) {
        if (result && !ValidCut(body, plane, *result)) result.reset();
        return result;
    };
    auto parts = checked(bounded ? CAD::SplitBodyByFaces(body, *bounded, face)
                                 : CAD::SplitBody(body, plane));
    if (!parts && !bounded) {
        parts = checked(Longitudinal(body, plane));
        if (!parts && blend_ && blend_->Matches(body)) {
            parts = checked(CutBlend(*blend_, plane));
        }
        if (!parts) {
            parts = checked(SectionPair(body, plane));
        }
    }
    if (!parts) {
        return false;
    }
    if (blend_ && blend_->Matches(body)) {
        blend_.reset();
    }
    body = std::move(parts->back_.front());
    for (size_t i = 1; i < parts->back_.size(); ++i) {
        shapes_.emplace_back(std::move(parts->back_[i]));
    }
    for (auto& part : parts->front_) {
        shapes_.emplace_back(std::move(part));
    }
    return true;
}
}
