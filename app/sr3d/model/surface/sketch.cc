/** @file sketch.cc
 * @brief Construct a feature on a native face. No display mesh coordinates enter the edit.
 */
#include "exact.h"
#include "boundary-snap.h"
#include "solid/boolean/boolean.h"
#include "solid/query/body-query.h"
#include <algorithm>
#include <numbers>

namespace XOS::Sr3d::Detail {
struct FaceSnapQuery {
    CAD::BodyQuery body_;
};

std::optional<StrokeSnap> FaceSnapIndex::Hit(
    const SurfaceModel&                    model,
    uint32_t                               triangle,
    const glm::dmat4&                      clip,
    glm::dvec2                             size,
    glm::dvec2                             cursor,
    const std::function<bool(glm::dvec3)>& visible) {
    if (!model.exact_ || !(size.x > 0. && size.y > 0.) ||
        !(std::abs(glm::determinant(clip)) > 0.)) {
        return {};
    }
    const auto end = std::upper_bound(
        model.pieces_.begin(),
        model.pieces_.end(),
        triangle,
        [](uint32_t t, const SurfacePiece& p) { return t < p.first_; });
    if (end == model.pieces_.begin()) {
        return {};
    }
    const auto& piece = *std::prev(end);
    const auto  id    = uint32_t(end - model.pieces_.begin() - 1);
    const auto  local = triangle - piece.first_;
    if (local >= piece.triangle_faces_.size() || piece.kind_ != SurfaceKind::SOLID ||
        id >= model.exact_->shapes_.size()) {
        return {};
    }
    if (!query_ || piece_ != id || source_.lock() != model.exact_) {
        auto body = std::get_if<CAD::Body>(&model.exact_->shapes_[id]);
        if (!body) {
            return {};
        }
        query_  = std::make_shared<FaceSnapQuery>(CAD::BodyQuery(*body));
        piece_  = id;
        source_ = model.exact_;
    }
    if (!query_->body_) {
        return {};
    }
    const auto face    = piece.triangle_faces_[local];
    const auto inverse = glm::inverse(clip);
    const auto scale   = size * glm::dvec2(.5, -.5);
    auto       ray     = [&](glm::dvec2 pixel) -> std::optional<glm::dvec3> {
        auto ndc       = (pixel - size * .5) / scale;
        auto unproject = [&](double z) {
            auto h = inverse * glm::dvec4(ndc, z, 1.);
            return model.origin_ + glm::dvec3(h) / h.w;
        };
        const auto start     = unproject(-1.);
        const auto direction = unproject(0.) - start;
        if (!std::isfinite(glm::length(start)) || !(glm::length(direction) > 0.)) {
            return {};
        }
        std::array<CAD::PickRay, 1> rays{
            CAD::PickRay{start, glm::normalize(direction)}
        };
        auto hits = query_->body_.FireRays(rays);
        if (hits.empty() || hits.front().status_ != CAD::PickStatus::HIT ||
            hits.front().hit_.face_ != face) {
            return {};
        }
        return hits.front().hit_.point_;
    };
    if (face < piece.planes_.size() && piece.planes_[face]) {
        auto       center = piece.planes_[face]->origin_;
        const auto h      = clip * glm::dvec4(center - model.origin_, 1.);
        if (h.w > 0.) {
            const auto at = size * .5 + scale * glm::dvec2(h) / h.w;
            // A trimmed or concave face can have its center in empty space.
            if (glm::distance(at, cursor) < 8. && visible(center)) {
                auto check = ray(at);
                if (check && glm::distance(*check, center) < 1.e-6) {
                    return StrokeSnap{SnapFeature::CENTER, center};
                }
            }
        }
    }
    if (auto point = ray(cursor)) {
        return StrokeSnap{SnapFeature::FACE, *point};
    }
    return {};
}

std::optional<StrokeSnap> FindStrokeSnap(
    const SurfaceModel&                    model,
    const glm::dmat4&                      clip,
    glm::dvec2                             size,
    glm::dvec2                             cursor,
    const std::function<bool(glm::dvec3)>& visible,
    bool                                   showEdges,
    bool                                   curves,
    bool                                   controls) {
    if (!model.exact_ || size.x <= 0 || size.y <= 0) {
        return {};
    }
    const auto scale    = size * glm::dvec2(.5, -.5);
    auto       screen   = [&](glm::dvec4 h) { return glm::dvec2(h) / h.w * scale + size * .5; };
    auto       project  = [&](glm::dvec3 p) { return clip * glm::dvec4(p - model.origin_, 1.); };
    auto       squared  = [](glm::dvec2 d) { return glm::dot(d, d); };
    auto       distance = [&](glm::dvec3 p) {
        auto h = project(p);
        return h.w > 0. ? squared(screen(h) - cursor) : 1.e100;
    };
    double                    best = 8. * 8.;
    std::optional<StrokeSnap> result;
    auto                      test = [&](glm::dvec3 point, SnapFeature kind) {
        double d = distance(point);
        if (d < best && visible(point)) {
            best   = d;
            result = StrokeSnap{kind, point};
        }
    };
    if (curves) {
        for (auto p : DrawingJunctions(model)) {
            test(p, SnapFeature::CROSSING);
        }
        for (const auto& section : model.sections_) {
            if (section.circle_center_) test(*section.circle_center_, SnapFeature::CENTER);
            for (auto p : section.anchors_) {
                test(p, SnapFeature::CURVE);
            }
        }
    }
    if (showEdges || controls) {
        for (size_t i = 0; i < model.pieces_.size() && i < model.exact_->shapes_.size(); ++i) {
            const auto& piece = model.pieces_[i];
            auto        body  = std::get_if<CAD::Body>(&model.exact_->shapes_[i]);
            if (piece.triangle_faces_.empty()) {
                continue;
            }
            if (body && showEdges) {
                for (auto p : body->Shell().vertices_) {
                    test(p, SnapFeature::VERTEX);
                }
                for (size_t j = 0; j < piece.edges_.size(); ++j) {
                    const auto& edge = piece.edges_[j];
                    if (edge.empty()) {
                        continue;
                    }
                    const auto middle = edge.size() == 2
                                            ? (glm::dvec3(edge[0]) + glm::dvec3(edge[1])) * .5
                                            : glm::dvec3(edge[edge.size() / 2]);
                    if (distance(model.origin_ + middle) > 81.) {
                        continue;
                    }
                    if (auto curve = body->EdgeCurve(j)) {
                        auto r = curve->Interval();
                        if (auto p = curve->Point(std::lerp(r.x, r.y, .5))) {
                            test(*p, SnapFeature::MIDPOINT);
                        }
                    }
                }
            } else if (controls && piece.columns_) {
                if (auto patch = std::get_if<CAD::Surface>(&model.exact_->shapes_[i])) {
                    if (auto net = patch->ControlNet()) {
                        for (auto p : net->controls_) {
                            if (p.w != 0.) {
                                test(glm::dvec3(p) / p.w, SnapFeature::CONTROL);
                            }
                        }
                    }
                }
            }
        }
    }
    // Anchors win over continuous strokes, even with small pointer jitter.
    if (result) {
        return result;
    }
    best       = 6. * 6.;
    auto trace = [&](const auto& line, auto evaluate, SnapFeature kind) {
        if (line.size() < 2) {
            return;
        }
        const auto count = double(line.size() - 1);
        auto       a     = clip * glm::dvec4(line.front(), 1.);
        for (size_t i = 1; i < line.size(); ++i) {
            auto b    = clip * glm::dvec4(line[i], 1.);
            auto prev = a;
            a         = b;
            if (!(prev.w > 0. && b.w > 0.)) {
                continue;
            }
            auto   start = screen(prev), delta = screen(b) - start;
            double denom = squared(delta);
            if (!(denom > 1.e-14)) {
                continue;
            }
            const double u = std::clamp(glm::dot(cursor - start, delta) / denom, 0., 1.);
            if (squared(start + u * delta - cursor) > 81.) {
                continue;
            }
            // The sampled chord supplies a bracket, never a committed point.
            const double fraction = u * prev.w / ((1. - u) * b.w + u * prev.w);
            const double t        = (double(i - 1) + fraction) / count;
            auto         point    = evaluate(t);
            if (!point) {
                continue;
            }
            if (line.size() > 2) {
                double lo = (i - 1) / count, hi = i / count;
                double d = distance(*point);
                for (int pass = 0; pass < 22 && d > 1.e-12; ++pass) {
                    const double l = std::lerp(lo, hi, 1. / 3.), r = std::lerp(lo, hi, 2. / 3.);
                    auto         p = evaluate(l), q = evaluate(r);
                    if (!p || !q) {
                        break;
                    }
                    auto dl = distance(*p), dr = distance(*q);
                    if (dl < d) {
                        d     = dl;
                        point = p;
                    }
                    if (dr < d) {
                        d     = dr;
                        point = q;
                    }
                    if (dl < dr) {
                        hi = r;
                    } else {
                        lo = l;
                    }
                }
            }
            test(*point, kind);
        }
    };
    for (size_t i = 0; curves && i < model.curves_.size() && i < model.exact_->curves_.size();
         ++i) {
        const auto& curve = model.exact_->curves_[i];
        const auto  r     = curve.Space().Range();
        trace(
            model.curves_[i],
            [&](double t) { return curve.Point(std::lerp(r.x, r.y, t)); },
            SnapFeature::CURVE);
    }
    if (showEdges) {
        for (size_t i = 0; i < model.pieces_.size() && i < model.exact_->shapes_.size(); ++i) {
            const auto& piece = model.pieces_[i];
            auto        body  = std::get_if<CAD::Body>(&model.exact_->shapes_[i]);
            if (!body) {
                continue;
            }
            for (size_t j = 0; j < piece.edges_.size(); ++j) {
                std::optional<CAD::HeldCurve> edge;
                trace(
                    piece.edges_[j],
                    [&](double t) -> std::optional<glm::dvec3> {
                        if (!edge) {
                            edge = body->EdgeCurve(j);
                        }
                        if (!edge) {
                            return {};
                        }
                        auto r = edge->Interval();
                        return edge->Point(std::lerp(r.x, r.y, t));
                    },
                    SnapFeature::EDGE);
            }
        }
    }
    return result;
}

std::optional<SketchPlane> FacePlane(const CAD::Body& body, uint32_t id) {
    const auto exact   = body.ExactFace(id);
    auto       support = exact ? std::get_if<CAD::Surface>(&exact->surface_) : nullptr;
    auto       plane   = support ? std::get_if<CAD::PlaneForm>(support->Form()) : nullptr;
    if (!plane) {
        return {};
    }
    // Native parameter directions may be reversed relative to the outward face.
    plane = &body.Shell().faces_[id].plane_;
    SketchPlane result{};
    result.origin_ = plane->origin_;
    auto n         = glm::normalize(glm::cross(plane->du_, plane->dv_));
    auto x         = std::abs(n.x) < .999 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0);
    result.normal_ = n;
    result.v_      = glm::normalize(glm::cross(n, x));
    result.u_      = glm::cross(result.v_, n);
    glm::dvec2 lo(1.e300), hi(-1.e300);
    auto       include = [&](glm::dvec3 pt) {
        auto uv = result.Local(pt);
        lo      = glm::min(lo, uv);
        hi      = glm::max(hi, uv);
        return uv;
    };
    for (auto use : body.FaceEdges(id)) {
        result.snaps_.push_back(include(body.Shell().vertices_.at(use.vertex_)));
        if (auto p = body.Shell().EdgePoint(use.edge_, .5)) {
            result.snaps_.push_back(include(*p));
        }
        if (auto curve = body.EdgeCurve(use.edge_); curve && curve->Kind() != CAD::EdgeKind::LINE) {
            for (int i = 1; i < 16; ++i) {
                if (auto p = body.Shell().EdgePoint(use.edge_, i / 16.)) {
                    include(*p);
                }
            }
        }
    }
    result.size_ = hi - lo;
    if (!(result.size_.x > 0 && result.size_.y > 0)) {
        return {};
    }
    auto center    = (lo + hi) * .5;
    result.origin_ = result.Point(center);
    for (auto& uv : result.snaps_) {
        uv -= center;
    }
    result.snaps_.emplace_back(0, 0);
    return result;
}

KnifeStage ClassifyKnife(const SurfaceModel& model, const SurfaceOperation& op) {
    if (!op.knife_ || op.path_.empty()) return KnifeStage::EVALUATE;
    const auto p = op.path_.back();
    const auto start = BoundarySnap(model, op, op.path_.front());
    if (!start || glm::distance(*start, op.path_.front()) > 1.e-6) return KnifeStage::FIX_START;
    if (op.path_.size() == 1) return KnifeStage::CONTINUE;
    const auto end = BoundarySnap(model, op, p);
    if (!end || glm::distance(*end, p) <= 1.e-6) return KnifeStage::EVALUATE;
    // Control points may lie outside the trimmed face. Test the curve only
    // once a boundary endpoint fixes the complete control polygon.
    if (op.tool_ == SurfaceTool::SPLINE && op.spline_ == SplineMode::CONTROL)
        return KnifeStage::CONTINUE;
    const auto& body = std::get<CAD::Body>(model.exact_->shapes_[op.piece_]);
    const auto& plane = *model.pieces_[op.piece_].planes_[op.ids_[0]];
    bool inside = false;
    for (const auto use : body.FaceEdges(op.ids_[0])) {
        auto edge = body.EdgeCurve(use.edge_);
        if (!edge || edge->Kind() != CAD::EdgeKind::LINE) return KnifeStage::EVALUATE;
        const auto& shell = body.Shell();
        auto a = plane.Local(shell.vertices_[use.vertex_]);
        auto b = plane.Local(shell.vertices_[shell.uses_[use.next_].vertex_]);
        if ((a.y > p.y) != (b.y > p.y) &&
            p.x < a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y)) inside = !inside;
    }
    return inside ? KnifeStage::CONTINUE : KnifeStage::EVALUATE;
}

std::optional<glm::dvec2>
BoundarySnap(const SurfaceModel& model, const SurfaceOperation& op, glm::dvec2 uv) {
    return BoundarySnap(model, op, uv, {});
}

std::optional<glm::dvec2> BoundarySnap(
    const SurfaceModel& model, const SurfaceOperation& op, glm::dvec2 uv, glm::dvec2 direction) {
    if (!model.exact_ || op.plane_ || op.domain_ != SurfaceDomain::FACE || op.ids_.size() != 1 ||
        op.piece_ >= model.pieces_.size() || op.piece_ >= model.exact_->shapes_.size()) {
        return {};
    }
    auto  id     = op.ids_[0];
    auto& planes = model.pieces_[op.piece_].planes_;
    auto  body   = std::get_if<CAD::Body>(&model.exact_->shapes_[op.piece_]);
    if (!body || id >= planes.size() || !planes[id]) {
        return {};
    }
    const auto&               plane = *planes[id];
    double                    best  = 1.e300;
    std::optional<glm::dvec2> result;
    for (auto use : body->FaceEdges(id)) {
        auto edge = body->EdgeCurve(use.edge_);
        if (!edge || edge->Kind() != CAD::EdgeKind::LINE) {
            continue;
        }
        auto a = body->Shell().EdgePoint(use.edge_, 0.), b = body->Shell().EdgePoint(use.edge_, 1.);
        if (!a || !b) {
            continue;
        }
        auto   p = plane.Local(*a), d = plane.Local(*b) - p;
        double length2 = glm::dot(d, d);
        if (length2 < 1.e-20) {
            continue;
        }
        double t = glm::dot(uv - p, d) / length2;
        if (direction != glm::dvec2{}) {
            const glm::dvec2 normal(-direction.y, direction.x);
            const double denom = glm::dot(d, normal);
            // A coincident edge is not a crossing. Its ends belong to adjacent trims.
            if (std::abs(denom) <= 1.e-12 * std::sqrt(length2) * glm::length(normal)) continue;
            t = glm::dot(uv - p, normal) / denom;
            if (!(t >= -1.e-12 && t <= 1. + 1.e-12)) continue;
        }
        auto   point    = p + d * std::clamp(t, 0., 1.);
        double distance = glm::distance(point, uv);
        if (distance < best) {
            result = point;
            best   = distance;
        }
    }
    return result;
}

bool ExactGeometry::ExtrudeProfile(const SurfaceOperation& op) {
    if ((!op.plane_ && (op.domain_ != SurfaceDomain::FACE || op.ids_.size() != 1)) ||
        !op.profile_) {
        return false;
    }
    auto body = shapes_.empty() ? nullptr : std::get_if<CAD::Body>(&shapes_[op.piece_]);
    const auto& p        = *op.profile_;
    const bool  separate = p.mode_ == ProfileMode::SEPARATE;
    if (!body && (!op.plane_ || (!separate && !op.Outline()))) {
        return false;
    }
    if (p.mode_ > ProfileMode::OUTLINE || p.width_ <= 1.e-6 || p.height_ <= 1.e-6 ||
        (op.tool_ != SurfaceTool::RECTANGLE && p.width_ != p.height_)) {
        return false;
    }
    for (double value : {p.u_, p.v_, p.width_, p.height_, p.angle_}) {
        if (!std::isfinite(value) || std::abs(value) > 1.e6) {
            return false;
        }
    }
    auto plane = op.plane_ ? std::optional{FreePlane(*op.plane_)} : FacePlane(*body, op.ids_[0]);
    if (!plane) {
        return false;
    }
    if (op.Outline()) {
        if (op.amount_ != 0.) return false;
        const bool circle = op.tool_ == SurfaceTool::CIRCLE;
        const size_t count = circle ? 1 : op.tool_ == SurfaceTool::RECTANGLE ? 4 : op.sides_;
        if (curves_.size() + count > 65536) return false;
        std::vector<CAD::Curve> edges;
        edges.reserve(count);
        if (circle) {
            auto arc = CAD::Curve::Arc(plane->Point({p.u_, p.v_}), plane->u_ * (.5 * p.width_),
                                       plane->normal_, 2. * std::numbers::pi);
            if (!arc) return false;
            edges.push_back(std::move(*arc));
        } else {
            const auto ring = ProfileRing(op.tool_, p, op.sides_);
            for (size_t i = 0; i < ring.size(); ++i) {
                auto segment = CAD::Curve::LineChecked(
                    plane->Point(ring[i]), plane->Point(ring[(i + 1) % ring.size()]));
                if (!segment) return false;
                edges.push_back(std::move(*segment));
            }
        }
        drawing_.reset();
        for (auto& edge : edges) {
            curves_.push_back(std::move(edge));
            curve_normals_.push_back(plane->normal_);
        }
        return true;
    }
    double depth = op.amount_;
    if (op.Through()) {
        const auto bounds = body->Bounds();
        if (!bounds) {
            return false;
        }
        depth = -1.01 * glm::distance(bounds->first, bounds->second);
        if (op.plane_) {
            // An independent construction plane can lie inside or beyond the target.
            // Center the cutting tool on the target's projected interval.
            const auto center = (bounds->first + bounds->second) * .5;
            plane->origin_ +=
                plane->normal_ * (glm::dot(center - plane->origin_, plane->normal_) - depth * .5);
        }
    }
    const bool cut = depth < 0;
    // Extend only the buried end to avoid a coincident cap in the boolean.
    const double   overlap = (separate || op.plane_) ? 0. : std::min(1.e-4, std::abs(depth) * .01);
    const double   bottom  = cut ? depth : -overlap;
    const double   height  = std::abs(depth) + overlap;
    CAD::PlaneForm base{plane->origin_ + bottom * plane->normal_, plane->u_, plane->v_};
    CAD::Body      tool;
    if (op.tool_ == SurfaceTool::CIRCLE) {
        base.origin_ += plane->u_ * p.u_ + plane->v_ * p.v_;
        tool = CAD::Cylinder(p.width_ * .5, height, base);
    } else {
        tool = CAD::Extrude(CAD::Region{ProfileRing(op.tool_, p, op.sides_), {}, base}, height);
    }
    if (!tool) {
        return false;
    }
    if (separate) {
        shapes_.emplace_back(std::move(tool));
        return true;
    }
    auto parts = CAD::Boolean(*body, tool, cut ? CAD::BoolOp::CUT : CAD::BoolOp::UNION);
    if (!parts && !op.plane_ && op.Through() && op.tool_ == SurfaceTool::CIRCLE) {
        plane->origin_ = plane->Point({p.u_, p.v_});
        auto next      = DrillBoss(*body, op.ids_[0], *plane, p.width_ * .5);
        if (!next) {
            return false;
        }
        *body = std::move(next);
        return true;
    }
    if (!parts || parts->empty() || (!cut && parts->size() != 1)) {
        return false;
    }
    double volume = 0;
    for (auto& part : *parts) {
        volume += part.Volume();
    }
    const double delta = volume - body->Volume();
    if (!(cut ? delta < -1.e-10 : delta > 1.e-10)) {
        return false;
    }
    shapes_[op.piece_] = parts->front();
    for (size_t i = 1; i < parts->size(); ++i) {
        shapes_.emplace_back((*parts)[i]);
    }
    return true;
}
}
