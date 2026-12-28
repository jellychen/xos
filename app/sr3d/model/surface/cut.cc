/** @file cut.cc
 * @brief Cut in the original model frame. Targets keep their indices and new parts append.
 */
#include "exact.h"
#include "solid/boolean/boolean.h"
#include "solid/curve/crossings.h"
#include "solid/curve/join.h"
#include "solid/curve/plane-section.h"
#include "solid/curve/recognition.h"
#include "solid/query/body-query.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
using P                    = glm::dvec3;
constexpr double kDistance = 1.e-7;
constexpr size_t kLimit    = 4096;

struct Blade {
    CAD::PlaneForm plane_;
    // Dual coordinate along the stroke in an oblique sweep. The two end
    // rulings have coordinates 0 and length_, even in screen space.
    P                              along_{};
    double                         length_{};
    std::optional<CAD::Body>       bounded_;
    uint32_t                       face_{};
    std::optional<CAD::SpatialArc> circle_;
    const CAD::Curve*              wire_{};

    bool Covers(P p) const {
        if (!length_) {
            return true;
        }
        const auto x = glm::dot(p - plane_.origin_, along_);
        return x >= -kDistance && x <= length_ + kDistance;
    }

    double Height(P p) const {
        return glm::dot(p - plane_.origin_, glm::cross(plane_.du_, plane_.dv_));
    }
};

std::optional<Blade>
MakeBlade(const ExactGeometry& model, const SurfaceOperation& op, const Cutter& ref) {
    const auto& cut = *op.cut_;
    Blade       blade;
    if (ref.piece_) {
        if (*ref.piece_ >= model.shapes_.size()) {
            return {};
        }
        const auto* body = std::get_if<CAD::Body>(&model.shapes_[*ref.piece_]);
        if (!body || ref.id_ >= body->Shell().faces_.size()) {
            return {};
        }
        auto support = FacePlane(*body, ref.id_);
        if (!support) {
            return {};
        }
        blade.plane_ = {support->origin_, support->u_, support->v_};
        if (!cut.extend_) {
            blade.bounded_ = *body;
            blade.face_    = ref.id_;
        }
        return blade;
    }
    if (ref.id_ >= model.curves_.size()) {
        return {};
    }
    const auto& curve = model.curves_[ref.id_];
    const bool  line  = curve.Controls().size() == 2 && curve.Space().Degree() == 1;
    if (op.domain_ == SurfaceDomain::AUTO && !(line && cut.extend_)) {
        blade.wire_ = &curve;
        return blade;
    }
    if (!line) {
        if (!curve.IsClosed()) {
            return {};
        }
        blade.circle_ = CAD::RecognizeCircle(curve);
        if (!blade.circle_ ||
            (cut.direction_ &&
             glm::length(glm::cross(*cut.direction_, blade.circle_->axis_)) > 1.e-9)) {
            return {};
        }
        return blade;
    }
    const auto range = curve.Space().Range();
    const auto a = curve.Point(range.x), b = curve.Point(range.y);
    if (!a || !b || !(glm::distance(*a, *b) > kDistance)) {
        return {};
    }
    auto direction     = cut.direction_ ? *cut.direction_ : model.SectionOf(ref.id_).plane_.normal_;
    const auto   u     = glm::normalize(*b - *a);
    const double shear = glm::dot(direction, u);
    auto         v     = direction - shear * u;
    const double scale = glm::length(v);
    if (!(scale > 1.e-8)) {
        return {};
    }
    v /= scale;
    blade.plane_ = {*a, u, v};
    if (!cut.extend_) {
        blade.length_ = glm::distance(*a, *b);
        blade.along_  = u - shear / scale * v;
    }
    return blade;
}

// Check the actual cap rather than the bounding box of the uncut body.
// Rational trim controls provide a conservative bound between vertices.
bool CoversCap(const Blade& blade, const CAD::Body& body) {
    const auto& shell = body.Shell();
    bool        found = false;
    for (size_t i = 0; i < shell.faces_.size(); ++i) {
        const auto& p      = shell.faces_[i].plane_;
        auto        normal = glm::cross(p.du_, p.dv_);
        if (std::abs(blade.Height(p.origin_)) > kDistance ||
            std::abs(
                glm::dot(glm::normalize(normal), glm::cross(blade.plane_.du_, blade.plane_.dv_))) <
                1. - 1.e-9) {
            continue;
        }
        for (auto use : body.FaceEdges(i)) {
            auto point = shell.vertices_.at(use.vertex_);
            if (std::abs(blade.Height(point)) > kDistance) {
                continue;
            }
            found = true;
            if (!blade.Covers(point)) {
                return false;
            }
            auto edge = body.EdgeCurve(use.edge_);
            if (!edge) {
                return false;
            }
            if (edge->Kind() == CAD::EdgeKind::LINE) {
                continue;
            }
            auto native = edge->Exact().Parameters();
            if (!native) {
                return false;
            }
            for (auto pole : native->Controls()) {
                if (!(pole.w > 0.) || !blade.Covers(P(pole) / pole.w)) {
                    return false;
                }
            }
        }
    }
    return found;
}

// An isoparametric cut is exact on a NURBS sheet if the full opposite
// isocurve is coplanar. A single crossing of one boundary is insufficient.
bool SplitPatch(ExactGeometry& model, uint32_t id, const Blade& blade) {
    auto&       patch = std::get<CAD::Surface>(model.shapes_[id]);
    const auto* net   = patch.ControlNet();
    if (!net || blade.bounded_ || blade.circle_) {
        return false;
    }
    for (unsigned fixed : {0u, 1u}) {
        auto r        = net->basis_[fixed].Range();
        auto boundary = patch.IsoCurveChecked(1 - fixed, net->basis_[1 - fixed].Range().x);
        if (!boundary) {
            continue;
        }
        auto section = CAD::SectionByPlane(*boundary, blade.plane_);
        if (!section || section->in_plane_ || !section->parts_.empty() ||
            section->parameters_.size() != 1) {
            continue;
        }
        auto t = section->parameters_.front();
        if (!(t > r.x && t < r.y)) {
            continue;
        }
        auto seam = patch.IsoCurveChecked(fixed, t);
        if (!seam || !std::ranges::all_of(seam->Controls(), [&](auto pole) {
                auto p = P(pole) / pole.w;
                return pole.w > 0. && std::abs(blade.Height(p)) <= kDistance && blade.Covers(p);
            })) {
            continue;
        }
        auto [a, b] = patch.Split(fixed, t);
        if (!a || !b) {
            return false;
        }
        patch = std::move(a);
        model.shapes_.emplace_back(std::move(b));
        return true;
    }
    return false;
}

bool CircularCut(ExactGeometry& model, uint32_t id, const CAD::SpatialArc& ring) {
    auto& body   = std::get<CAD::Body>(model.shapes_[id]);
    auto  bounds = body.Bounds();
    if (!bounds) {
        return false;
    }
    double     reach = glm::length(bounds->second - bounds->first);
    const auto center =
        ring.center_ + ring.axis_ * glm::dot(body.Centroid() - ring.center_, ring.axis_);
    auto tool = CAD::Cylinder(
        ring.radius_,
        reach * 2.,
        {center - reach * ring.axis_, ring.reference_, glm::cross(ring.axis_, ring.reference_)});
    if (!tool) {
        return false;
    }
    auto outer = CAD::Boolean(body, tool, CAD::BoolOp::CUT);
    auto inner = CAD::Boolean(body, tool, CAD::BoolOp::INTERSECT);
    if (!outer || outer->empty() || !inner || inner->empty()) {
        return false;
    }
    double volume = 0.;
    P      moment{};
    for (auto* group : {&*outer, &*inner}) {
        for (const auto& fragment : *group) {
            if (!fragment || !(fragment.Volume() > 0.)) {
                return false;
            }
            volume += fragment.Volume();
            moment += fragment.Volume() * (fragment.Centroid() - body.Centroid());
        }
    }
    if (!(std::abs(volume - body.Volume()) <= 1.e-8 * body.Volume() &&
          glm::length(moment) <= 1.e-8 * body.Volume() * reach)) {
        return false;
    }
    body = std::move(outer->front());
    for (size_t i = 1; i < outer->size(); ++i) {
        model.shapes_.emplace_back(std::move((*outer)[i]));
    }
    for (auto& part : *inner) {
        model.shapes_.emplace_back(std::move(part));
    }
    return true;
}

bool CutWire(
    ExactGeometry&            model,
    uint32_t                  id,
    const SurfaceCut&         cut,
    const std::vector<Blade>& blades,
    std::vector<bool>&        used) {
    const auto&         curve   = model.curves_[id];
    const auto          range   = curve.Space().Range();
    const double        epsilon = (range.y - range.x) * 1.e-9;
    const bool          closed  = curve.IsClosed();
    std::vector<double> knots;
    for (size_t i = 0; i < blades.size(); ++i) {
        const auto& blade  = blades[i];
        auto        insert = [&](double parameter) {
            if (parameter <= range.x + epsilon || parameter >= range.y - epsilon) {
                if (!closed) {
                    return;
                }
                parameter = range.x;
            }
            knots.push_back(parameter);
            used[i] = true;
        };
        if (blade.wire_) {
            auto hits = CAD::Crossings(curve, *blade.wire_, cut.direction_, kDistance);
            if (!hits) {
                return false;
            }
            for (const auto& hit : *hits) {
                insert(hit.parameters_.x);
            }
        } else {
            auto section = CAD::SectionByPlane(curve, blade.plane_);
            if (!section || section->in_plane_ || !section->parts_.empty()) {
                return false;
            }
            for (auto t : section->parameters_) {
                if (blade.bounded_) {
                    auto p = curve.Point(t);
                    if (!p) {
                        return false;
                    }
                    auto inside =
                        CAD::BodyQuery(*blade.bounded_).Contains(blade.face_, *p, kDistance);
                    if (!inside) {
                        return false;
                    }
                    if (!*inside) {
                        continue;
                    }
                }
                insert(t);
            }
        }
        if (knots.size() > kLimit) {
            return false;
        }
    }
    std::ranges::sort(knots);
    knots.erase(
        std::unique(knots.begin(), knots.end(), [&](auto a, auto b) { return b - a <= epsilon; }),
        knots.end());
    if (knots.empty() || (closed && knots.size() < 2)) {
        return false;
    }
    // Do not introduce a third cut at the representation seam of a circle.
    const bool wrap = closed && knots.front() != range.x;
    if (!closed) {
        knots.insert(knots.begin(), range.x);
    }
    if (!wrap) {
        knots.push_back(range.y);
    }
    std::vector<CAD::Curve> segments;
    for (size_t i = 1; i < knots.size(); ++i) {
        auto span = curve.Segment(knots[i - 1], knots[i]);
        if (!span) {
            return false;
        }
        segments.push_back(std::move(*span));
    }
    if (wrap) {
        auto end   = curve.Segment(knots.back(), range.y);
        auto start = curve.Segment(range.x, knots.front());
        if (!end || !start) {
            return false;
        }
        auto arc = CAD::JoinCurves(*end, *start, kDistance);
        if (!arc) {
            return false;
        }
        segments.push_back(std::move(*arc));
    }
    auto normal       = model.curve_normals_.at(id);
    model.curves_[id] = std::move(segments.front());
    for (size_t i = 1; i < segments.size(); ++i) {
        model.curves_.push_back(std::move(segments[i]));
        model.curve_normals_.push_back(normal);
    }
    return true;
}
}

bool ExactGeometry::Cut(const SurfaceOperation& op) {
    const auto& cut   = *op.cut_;
    const bool  wires = op.domain_ == SurfaceDomain::AUTO;
    if ((!wires && op.domain_ != SurfaceDomain::BODY) || op.ids_.empty() || cut.tools_.empty() ||
        cut.tools_.size() > 256 || op.ids_.size() > kLimit / cut.tools_.size() ||
        op.piece_ != (wires ? 0 : op.ids_.front()) ||
        (cut.direction_ && !(std::abs(glm::length(*cut.direction_) - 1.) < 1.e-9))) {
        return false;
    }
    auto ids = op.ids_;
    std::ranges::sort(ids);
    if (ids.back() >= (wires ? curves_.size() : shapes_.size()) ||
        std::ranges::adjacent_find(ids) != ids.end()) {
        return false;
    }
    std::vector<Blade> blades;
    for (auto it = cut.tools_.begin(); it != cut.tools_.end(); ++it) {
        if (std::find(cut.tools_.begin(), it, *it) != it ||
            (wires && !it->piece_ && std::ranges::binary_search(ids, it->id_)) ||
            (!wires && it->piece_ && std::ranges::binary_search(ids, *it->piece_))) {
            return false;
        }
        auto blade = MakeBlade(*this, op, *it);
        if (!blade) {
            return false;
        }
        blades.push_back(std::move(*blade));
    }
    std::vector<bool> used(blades.size());
    if (wires) {
        drawing_.reset();
    }
    const size_t start = shapes_.size() + curves_.size();
    for (auto id : op.ids_) {
        if (wires) {
            if (!CutWire(*this, id, cut, blades, used)) {
                return false;
            }
        } else {
            // All face and curve cutters refer to the original snapshot. A
            // subsequent cutter also acts on fragments of this target only.
            const size_t first = shapes_.size();
            for (size_t i = 0; i < blades.size(); ++i) {
                const auto&  blade = blades[i];
                const size_t stop  = shapes_.size();
                for (size_t j = first; j <= stop; ++j) {
                    const uint32_t part   = j == first ? id : uint32_t(j - 1);
                    const auto     before = shapes_.size();
                    if (std::holds_alternative<CAD::Surface>(shapes_[part])) {
                        if (!SplitPatch(*this, part, blade)) {
                            continue;
                        }
                    } else if (!std::holds_alternative<CAD::Body>(shapes_[part])) {
                        return false;
                    } else if (blade.circle_) {
                        if (!CircularCut(*this, part, *blade.circle_)) {
                            continue;
                        }
                    } else {
                        if (!Slice(
                                part,
                                blade.plane_,
                                blade.bounded_ ? &*blade.bounded_ : nullptr,
                                blade.face_)) {
                            continue;
                        }
                        if (blade.length_) {
                            if (!CoversCap(blade, std::get<CAD::Body>(shapes_[part]))) {
                                return false;
                            }
                            for (size_t k = before; k < shapes_.size(); ++k) {
                                if (!CoversCap(blade, std::get<CAD::Body>(shapes_[k]))) {
                                    return false;
                                }
                            }
                        }
                    }
                    used[i] = true;
                    if (shapes_.size() + curves_.size() > start + kLimit) {
                        return false;
                    }
                }
            }
            if (shapes_.size() == first) {
                return false;
            }
        }
        if (shapes_.size() + curves_.size() > start + kLimit) {
            return false;
        }
    }
    return std::ranges::all_of(used, [](bool hit) { return hit; });
}
}
