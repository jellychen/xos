/** @file viewport.cc
 * @brief Pick native entities in projected space and drag one signed dimension in model units.
 */
#include "../dashboard/renderer.h"
#include "tools.h"
#include "app/sr3d/model/surface/blend-grip.h"
#include "boolean-frame.h"
#include "app/sr3d/components/res/assets.h"
#include "app/sr3d/model/surface/bridge-handles.h"
#include "sketch-input.h"
#include "profile-pick.h"
#include "app/sr3d/model/surface/primitive-grip.h"
#include "knife-input.h"
#include "line-dimensions.h"
#include "navigation.h"
#include "app/sr3d/model/surface/boundary-snap.h"
#include "app/sr3d/event/basis.h"
#include <format>
#include "app/sr3d/model/pick-view.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/object-transform.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/scene.h"
#include "app/sr3d/components/module/surface/extrusion-handles.h"
#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::Sr3d::Detail {
namespace {
using Domain = SurfaceDomain;
using Tool   = SurfaceTool;

glm::vec2 Screen(glm::mat4 clip, glm::vec3 p, SkSize size) {
    return ProfileScreen(clip, p, {size.width(), size.height()});
}

SurfacePick PickCurve(
    const std::vector<std::vector<glm::vec3>>& curves,
    glm::mat4                                  clip,
    SkSize                                     size,
    glm::vec2                                  cursor,
    bool                                       snap,
    std::optional<uint32_t>                    only = {},
    const PickView*                            view = nullptr) {
    return ProjectCurve(curves, clip, {size.width(), size.height()}, cursor, snap, only, view);
}

}

Ruler::Hit DashboardRenderer::MeasureHit(SkPoint point, SkSize size, bool forceSnap, glm::dvec3* local) {
    if (!input_.surface_) {
        return SurfaceHit(point, size);
    }
    if ((!input_.Measuring() && !local) || !camera_ || size.isEmpty() ||
        !SkRect::MakeSize(size).contains(point.x(), point.y()) ||
        size_t(input_.active_) >= entries_.size()) {
        return {};
    }
    const auto& entry = entries_[input_.active_];
    if (!entry.root_ || !entry.root_->visible_ || !entry.version_ || !entry.version_->surface_) {
        return {};
    }
    const auto&      model   = *entry.version_->surface_;
    const auto&      draft   = *input_.surface_;
    const auto&      options = draft.view_;
    const auto       world   = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    const glm::dmat4 clip    = ClipTransform(size) * world;
    const glm::dvec2 extent(size.width(), size.height()), cursor(point.x(), point.y());
    auto             query = Picking(size, input_);
    if (!query) {
        return {};
    }
    const bool snap    = forceSnap || draft.snap_;
    auto       visible = [&](glm::dvec3 p) {
        return !options.faces_ || options.xray_ || query->Visible(p - model.origin_);
    };
    std::optional<StrokeSnap> hit;
    if (snap) {
        hit = FindStrokeSnap(
            model,
            clip,
            extent,
            cursor,
            visible,
            options.edges_ && draft.wire_,
            options.curves_ && options.curve_points_,
            options.controls_ && draft.wire_);
    }
    if (!hit && options.faces_) {
        auto triangles = query->Select(2, glm::vec2(cursor));
        if (triangles.empty()) {
            return {};
        }
        // A free ray is still a measurement when object snapping is off.
        // Only the attraction to the center of a planar face is optional.
        hit = surface_gesture_.face_snap_.Hit(
            model, triangles.front(), clip, extent, cursor, [&](glm::dvec3 p) {
                return snap && options.face_points_ && visible(p);
            });
        if (!hit) {
            auto ray = SurfaceHit(point, size);
            if (local && ray) {
                const auto& r = *ray;
                *local = glm::inverse(glm::dmat4(world)) * glm::dvec4(r[0], r[1], r[2], 1.);
            }
            return ray;
        }
    }
    if (!hit) {
        return {};
    }
    if (local) *local = hit->position_ - model.origin_;
    const auto p = glm::dmat4(world) * glm::dvec4(hit->position_ - model.origin_, 1.);
    return Ruler::Point{float(p.x), float(p.y), float(p.z)};
}

SurfacePick DashboardRenderer::HitSurfacePart(glm::vec2 cursor, SkSize size) {
    const auto query = Picking(size, input_);
    if (!query) {
        return {};
    }
    const auto& entry = entries_[input_.active_];
    const auto& model = *entry.version_->surface_;
    const auto  clip =
        ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    const auto& draft = *input_.surface_;
    surface_gesture_.hit_point_.reset();
    if (draft.InCut() && input_.surface_source_) {
        const auto& source = *input_.surface_source_->surface_;
        if ((draft.CuttingCurves() || draft.picking_tools_) && draft.view_.curves_) {
            // A stroke inside the stock must remain pickable as a cutter.
            auto hit = PickCurve(source.curves_, clip, size, cursor, false);
            if (hit.parameter_ &&
                (!draft.picking_tools_ || draft.EligibleCutter(source, Cutter{hit.id_}))) {
                hit.parameter_ = 0.;
                return hit;
            }
        }
        if ((!draft.picking_tools_ && draft.CuttingCurves()) || !draft.view_.faces_) {
            return {};
        }
        const auto triangles = query->Select(2, cursor);
        if (triangles.empty()) {
            return {};
        }
        for (uint32_t i = 0; i < source.pieces_.size(); ++i) {
            const auto& piece = source.pieces_[i];
            auto        local = triangles.front() - piece.first_;
            if (local >= piece.triangle_faces_.size() || draft.Hidden(i)) {
                continue;
            }
            if (draft.picking_tools_) {
                auto face = piece.triangle_faces_[local];
                if (draft.EligibleCutter(source, {face, i})) {
                    return {Domain::FACE, i, face};
                }
            } else if (piece.kind_ != SurfaceKind::DISK) {
                return {Domain::BODY, i, i};
            }
        }
        return {};
    }
    if ((draft.InBoolean() || draft.picking_extrude_targets_) && input_.surface_source_) {
        const auto& source    = *input_.surface_source_->surface_;
        const auto  triangles = query->Select(2, cursor);
        if (!triangles.empty()) {
            for (uint32_t i = 0; i < source.pieces_.size(); ++i) {
                const auto& piece = source.pieces_[i];
                if (triangles.front() - piece.first_ < piece.triangle_faces_.size() &&
                    piece.kind_ == SurfaceKind::SOLID) {
                    return {Domain::BODY, i, i};
                }
            }
        }
        return {};
    }
    const auto visible = [&](glm::vec3 point) {
        return !draft.view_.faces_ || draft.view_.xray_ || query->Visible(point);
    };
    const bool pickProfile = (!draft.pending_ || draft.pending_ == Tool::EXTRUDE) &&
                             !draft.matching_ && (!draft.Active() || draft.SelectingRegions());
    if (pickProfile && draft.view_.curves_) {
        if (draft.curve_ && draft.Allows(Domain::POINT)) {
            SurfacePick pole;
            pole.id_           = draft.curve_->id_;
            float       best   = 8.f;
            const auto& points = draft.curve_->poles_;
            for (uint32_t j = 0; j < points.size(); ++j) {
                const auto distance = glm::distance(cursor, Screen(clip, points[j], size));
                if (distance < best) {
                    pole.pole_index_ = j;
                    best             = distance;
                }
            }
            if (pole.pole_index_) {
                return pole;
            }
        }
        auto profile = PickDrawing(model, clip, {size.width(), size.height()}, cursor,
                                   draft.view_.faces_ && !draft.view_.xray_ ? query.get() : nullptr,
                                   draft.Allows(Domain::EDGE), draft.Allows(Domain::FACE),
                                   surface_gesture_.hit_point_);
        if (profile.parameter_ || profile.region_ || model.pieces_.empty()) return profile;
    }
    float       best = 7.f;
    SurfacePick hit;
    for (uint32_t i = 0; i < model.pieces_.size(); ++i) {
        const auto& piece = model.pieces_[i];
        if (draft.Allows(Domain::POINT) ||
            (draft.filter_ == SurfaceDraft::kDefault && piece.columns_ && !draft.pending_ &&
             !draft.matching_)) {
            for (uint32_t j = 0; j < piece.points_.size(); ++j) {
                const auto p = piece.points_[j];
                float      d = glm::distance(Screen(clip, p, size), cursor);
                if (d < best && (piece.columns_ || visible(p))) {
                    best = d;
                    hit  = {Domain::POINT, i, j};
                }
            }
        }
        if (draft.wire_ && draft.Allows(Domain::EDGE)) {
            for (uint32_t j = 0; j < piece.edges_.size(); ++j) {
                const auto& line = piece.edges_[j];
                for (size_t k = 1; k < line.size(); ++k) {
                    auto  a = Screen(clip, line[k - 1], size);
                    auto  v = Screen(clip, line[k], size) - a;
                    float t = std::clamp(
                        glm::dot(cursor - a, v) / std::max(1.e-9f, glm::dot(v, v)), 0.f, 1.f);
                    float d = glm::distance(a + t * v, cursor);
                    if (d < best && visible(glm::mix(line[k - 1], line[k], t))) {
                        best                        = d;
                        hit                         = {Domain::EDGE, i, j};
                        surface_gesture_.hit_point_ = glm::mix(line[k - 1], line[k], t);
                    }
                }
            }
        }
    }
    if (hit.domain_ == Domain::EDGE && draft.BodyFirst(hit.piece_) &&
        !model.pieces_[hit.piece_].columns_) {
        return {Domain::BODY, hit.piece_, hit.piece_};
    }
    if (hit.domain_ != Domain::AUTO ||
        (!draft.Allows(Domain::FACE) && !draft.Allows(Domain::BODY))) {
        return hit;
    }
    if (pickProfile && draft.view_.curves_ && draft.Allows(Domain::FACE)) {
        hit = ProjectRegion(model, clip, {size.width(), size.height()}, cursor,
                            draft.view_.faces_ && !draft.view_.xray_ ? query.get() : nullptr,
                            surface_gesture_.hit_point_);
        if (hit.region_) {
            return hit;
        }
    }
    if (!draft.view_.faces_) {
        return {};
    }
    const auto faces = query->Select(2, cursor);
    if (faces.empty()) {
        return {};
    }
    for (uint32_t i = 0; i < model.pieces_.size(); ++i) {
        const auto& piece = model.pieces_[i];
        auto        local = faces.front() - piece.first_;
        if (local >= piece.triangle_faces_.size()) {
            continue;
        }
        surface_gesture_.hit_triangle_ = faces.front();
        if (draft.BodyFirst(i) || !draft.Allows(Domain::FACE)) {
            return {Domain::BODY, i, i};
        }
        auto id = piece.triangle_faces_[local];
        if (id < piece.planes_.size() && piece.planes_[id]) {
            const auto& plane = *piece.planes_[id];
            if (auto uv = SketchHit(
                    plane,
                    model.origin_,
                    clip,
                    {size.width(), size.height()},
                    cursor,
                    false,
                    false)) {
                surface_gesture_.hit_point_ = plane.Point(*uv) - model.origin_;
            }
        }
        return {Domain::FACE, i, id};
    }
    return {};
}

/** @brief Keep the handle anchored in the original local frame while preview topology changes. */
void DashboardRenderer::SurfaceHandle() {
    const auto& draft = *input_.surface_;
    if (draft.InCut() || !draft.Selected() || !draft.engaged_ || draft.matching_ ||
        draft.picking_extrude_targets_ || draft.PickingExtrusion() || draft.Immediate() || draft.Drawing() ||
        draft.op_.Through() || input_.tool_ == ViewportTool::HAND) {
        return;
    }
    const auto& entry  = entries_[input_.active_];
    const auto& source = input_.surface_source_;
    const auto& op     = draft.op_;
    const auto& pieces = source->surface_->pieces_;
    const auto* piece = op.piece_ < pieces.size() ? &pieces[op.piece_] : nullptr;
    const bool first = pieces.empty() && op.Primitive();
    if (!piece && !first && !op.FromCurve() && !op.profile_ && !draft.offset_guide_) return;
    const auto& cage   = *source->cage_;
    const auto  id     = op.plane_ ? 0u : op.ids_.back();
    glm::vec3   origin(0), axis(0);
    std::optional<BlendGrip> blend;
    axis[op.axis_] = 1;
    if (op.tool_ == Tool::OFFSET_CURVE) {
        if (!draft.offset_guide_) return;
        axis = draft.offset_guide_->axis_;
        origin = draft.offset_guide_->point_;
        if (draft.candidate_ && !draft.candidate_->surface_->history_.empty()) {
            origin += axis * float(draft.candidate_->surface_->history_.back().amount_);
        }
    } else if (op.Primitive()) {
        const auto grip = PrimitiveGrip::For(*source->surface_, op,
            draft.candidate_ ? draft.candidate_->surface_.get() : nullptr);
        origin = grip.point_;
        axis = grip.velocity_;
    } else if (op.tool_ == Tool::SLICE) {
        origin = piece->CutCenter(op.axis_, op.amount_);
    } else if (op.FromCurve()) {
        const auto& section = op.source_ == ExtrudeSource::PROFILE
                                  ? source->surface_->Regions()[id]
                                  : source->surface_->sections_.at(id);
        origin              = section.plane_.origin_ - source->surface_->origin_;
        if (op.Region() && draft.region_grip_ && section.Contains(*draft.region_grip_)) {
            origin = section.plane_.Point(*draft.region_grip_) - source->surface_->origin_;
        } else if (op.Region() && !section.triangles_.empty()) {
            const auto t = section.triangles_.front();
            const auto uv =
                (section.outline_[t.x] + section.outline_[t.y] + section.outline_[t.z]) / 3.;
            origin = section.plane_.Point(uv) - source->surface_->origin_;
        } else if (surface_gesture_.grip_) {
            const glm::dvec3 p = glm::dvec3(*surface_gesture_.grip_) + source->surface_->origin_;
            if (op.Region() && section.Contains(section.plane_.Local(p))) {
                origin = section.plane_.Point(section.plane_.Local(p)) - source->surface_->origin_;
            }
        }
        axis = section.plane_.normal_;
    } else if (op.profile_) {
        const auto& plane = draft.Support(*source->surface_);
        origin = plane.Point({op.profile_->u_, op.profile_->v_}) - source->surface_->origin_;
        axis   = plane.normal_;
    } else if (op.domain_ == Domain::POINT) {
        origin = piece->points_.at(id);
        if (op.tool_ == Tool::CORNER) {
            axis = origin - glm::vec3(piece->center_);
        }
    } else if (op.domain_ == Domain::EDGE) {
        const auto edge = draft.seeds_.empty() ? id : draft.seeds_.back();
        const auto& line = piece->edges_.at(edge);
        if (line.empty()) {
            return;
        }
        origin = line.size() == 2 ? .5f * (line.front() + line.back()) : line[line.size() / 2];
        if (!UsesAxis(op.tool_)) {
            // Use the picked segment, not a chord across an entire circular
            // rim or the last edge of an automatically expanded tangent chain.
            origin = surface_gesture_.grip_.value_or(origin);
            axis = origin - glm::vec3(piece->center_);
            glm::vec3 tangent{};
            float best = std::numeric_limits<float>::max();
            for (size_t i = 1; i < line.size(); ++i) {
                const auto d = line[i] - line[i - 1];
                const auto length2 = glm::dot(d, d);
                if (!(length2 > 1.e-12f)) continue;
                const auto p = origin - line[i - 1];
                const auto dist = glm::length(p - d * std::clamp(glm::dot(p, d) / length2, 0.f, 1.f));
                if (dist < best) {
                    tangent = d;
                    best = dist;
                }
            }
            if (glm::length(tangent) > 1.e-5f) {
                auto t = glm::normalize(tangent);
                axis -= glm::dot(axis, t) * t;
            }
            if (IsBlend(op.tool_) || op.tool_ == Tool::VARIABLE) {
                blend = BlendGripFrame(*source->surface_, op.piece_, edge);
                if (blend) axis = blend->axis_;
            }
        }
    } else {
        float     weight = 0;
        glm::vec3 normal{};
        for (size_t i = 0; i < piece->triangle_faces_.size(); ++i) {
            if (op.domain_ != Domain::BODY && piece->triangle_faces_[i] != id) {
                continue;
            }
            auto face = cage.Face(piece->first_ + i);
            auto a = cage.points_[face[0]], b = cage.points_[face[1]], c = cage.points_[face[2]];
            const auto n = glm::cross(b - a, c - a);
            origin += (a + b + c) * (glm::length(n) / 3.f);
            normal += n;
            weight += glm::length(n);
        }
        if (!(weight > 0)) {
            return;
        }
        origin /= weight;
        if (op.FaceExtrude() || op.tool_ == Tool::PUSH || op.tool_ == Tool::SHELL || op.tool_ == Tool::THICKEN) {
            axis = normal;
            // Use the local normal on round walls instead of averaging around a cylinder.
            if (glm::length(normal) < weight * .99f &&
                surface_gesture_.triangle_ < cage.offsets_.size() - 1) {
                const auto face = cage.Face(surface_gesture_.triangle_);
                origin          = cage.FaceCenter(surface_gesture_.triangle_);
                axis            = {};
                for (auto v : face) {
                    const auto& n = source->display_->Vertices()[v].normal_;
                    axis += glm::vec3(n.x_, n.y_, n.z_);
                }
            }
        }
    }
    if (!op.profile_ && !op.CurveEdit() && (op.domain_ == Domain::EDGE || op.domain_ == Domain::FACE) &&
        surface_gesture_.grip_) {
        origin = *surface_gesture_.grip_;
    }
    if (glm::length(axis) < 1.e-6f) {
        axis = {0, 0, 1};
    }
    if (!op.Primitive()) axis = glm::normalize(axis);
    if (op.TwoSided()) {
        if (op.FaceExtrude() && op.ids_.size() > 1) {
            if (auto common = FaceSweepAxis(*source->surface_, op, true)) axis = *common;
        } else if (op.extrude_axis_) axis = *op.extrude_axis_;
        if (draft.extrude_pivot_) origin = *draft.extrude_pivot_;
    }
    const auto support = origin;
    if (blend && draft.HasContactRing() && draft.candidate_ && draft.candidate_->surface_) {
        // A pending oversized request can be far away from the last safe preview.
        const auto& history = draft.candidate_->surface_->history_;
        if (!history.empty() && IsBlend(history.back().tool_))
            origin = blend->Pivot(origin, SurfaceReadout(history.back(), false));
    }
    if (op.TwoSided() || op.profile_ ||
        (draft.candidate_ && (op.tool_ == Tool::PUSH || op.tool_ == Tool::MOVE))) {
        origin += axis * float(op.amount_);
    }
    const auto world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    handle_origin_   = world * glm::vec4(origin, 1);
    handle_axis_     = glm::mat3(world) * axis;
    if (!(glm::length(handle_axis_) > 1.e-6f)) {
        return;
    }
    if (op.TwoSided()) {
        reverse_origin_       = world * glm::vec4(support - axis * float(op.secondary_), 1);
        reverse_haft_         = helpers_->CreateChild<Nerion::Haft>();
        reverse_haft_->guide_ = true;
    }
    haft_         = helpers_->CreateChild<Nerion::Haft>();
    haft_->guide_ = op.TwoSided() || op.tool_ == Tool::OFFSET_CURVE || IsBlend(op.tool_) || op.tool_ == Tool::VARIABLE;
    haft_->centered_ = IsBlend(op.tool_);
    OrientHandle();
    SurfaceHandleHover(wire_size_);
}

std::optional<ContactDial> DashboardRenderer::SurfaceDial(SkSize size) const {
    if (!input_.surface_ || !input_.surface_->HasContactRing()) return {};
    const auto pivot = SurfaceGrip(size);
    if (!pivot) return {};
    const auto& g = surface_gesture_;
    return ContactDial{{pivot->x(), pivot->y()}, g.ring_hot_, g.ring_capture_};
}

SkRect DashboardRenderer::SurfaceHandleBounds(SkSize size) const {
    if (!input_.surface_ || !haft_ || !camera_ || size.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    const auto clip   = ClipTransform(size);
    auto       extent = [&](glm::vec3 origin, float direction) {
        const auto p    = Screen(clip, origin, size);
        const auto axis = Screen(clip, origin + LeverAxis(origin), size) - p;
        const auto q    = glm::length(axis) > .0001f
                                    ? p + direction * (haft_->guide_ ? 52.f : 42.f) * glm::normalize(axis)
                                    : p;
        return SkRect::MakeLTRB(
                   std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x), std::max(p.y, q.y))
            .makeOutset(14, 14);
    };
    const auto& op     = input_.surface_->op_;
    const float sign   = reverse_haft_ && surface_gesture_.HandleSpan(op.amount_ + op.secondary_) < 0 ? -1.f : 1.f;
    auto        bounds = extent(handle_origin_, sign);
    if (haft_->centered_) {
        const auto p = Screen(clip, handle_origin_, size);
        bounds = SkRect::MakeXYWH(p.x - 29, p.y - 29, 58, 58);
    }
    if (reverse_haft_) {
        bounds.join(extent(reverse_origin_, -sign));
    }
    if (auto dial = SurfaceDial(size)) {
        const float r = ContactDial::radius + 7.f;
        bounds.join(SkRect::MakeXYWH(dial->center_.x - r, dial->center_.y - r, 2*r, 2*r));
    }
    return bounds;
}

std::optional<SkPoint> DashboardRenderer::SurfaceGrip(SkSize size) const {
    if (!input_.surface_ || !haft_ || !camera_ || size.isEmpty()) {
        return {};
    }
    const auto& g = surface_gesture_;
    const bool  reverse =
        reverse_haft_ && (g.handle_capture_ ? g.reverse_handle_ : input_.surface_->second_);
    const auto p = Screen(ClipTransform(size), reverse ? reverse_origin_ : handle_origin_, size);
    if (p.x < 0 || p.x > size.width() || p.y < 0 || p.y > size.height()) {
        return {};
    }
    return SkPoint::Make(p.x, p.y);
}

std::optional<std::pair<SkPoint, std::string>> DashboardRenderer::SurfaceDimension(
    SkSize size,
    SkRect obstacle) const {
    if (!haft_ || !haft_->guide_ || !input_.surface_) {
        return {};
    }
    const auto& draft = *input_.surface_;
    const auto& op    = draft.op_;
    if (!op.HasExtent() || draft.rejected_) {
        return {};
    }
    auto pivot = SurfaceGrip(size);
    if (!pivot) {
        return {};
    }
    const auto& g       = surface_gesture_;
    const bool  reverse = reverse_haft_ && (g.handle_capture_ ? g.reverse_handle_ : draft.second_);
    const bool  secondary =
        (reverse_haft_ ? reverse : draft.second_) && op.Paired() && !draft.symmetric_;
    const bool angle  = secondary && op.tool_ == Tool::ANGLED;
    const auto value  = SurfaceReadout(op, secondary);
    const auto origin = reverse ? reverse_origin_ : handle_origin_;
    // Keep the label on the same side of the guide when switching ends.
    const auto tip = Screen(ClipTransform(size), origin + LeverAxis(origin), size);
    if (reverse_haft_ || haft_->centered_) {
        const glm::vec2 p(pivot->x(), pivot->y());
        const auto label = GuideLabel(
            p, tip - p, {size.width(), size.height()},
            {obstacle.left(), obstacle.top(), obstacle.right(), obstacle.bottom()},
            draft.HasContactRing() ? ContactDial::radius + 9.f : 0.f);
        if (!label) return {};
        return std::pair{SkPoint::Make(label->x, label->y),
                         std::format("{:.3f}{}", value, angle ? "°" : " mm")};
    }
    const bool below = tip.y < pivot->y();
    constexpr float gap = 15.f;
    float      y     = pivot->y() + (below ? gap : -26.f - gap);
    if (y < 6 || y + 26 > size.height() - 62) {
        y = pivot->y() + (below ? -26.f - gap : gap);
    }
    const float x = std::clamp(pivot->x() - 49.f, 64.f, std::max(64.f, size.width() - 106.f));
    return std::pair{
        SkPoint::Make(x, std::max(6.f, y)), std::format("{:.3f}{}", value, angle ? "°" : " mm")};
}

const char* DashboardRenderer::SurfaceHandleCursor() const {
    if (!input_.surface_) {
        return nullptr;
    }
    if (input_.surface_->InBoolean()) {
        if (surface_gesture_.moving_tool_) {
            return "grabbing";
        }
        return surface_gesture_.boolean_hover_ >= 0 ? "grab" : nullptr;
    }
    if (!haft_) {
        return nullptr;
    }
    if (surface_gesture_.handle_capture_) {
        return "grabbing";
    }
    return surface_gesture_.ring_hot_ || haft_->Hovered() == Nerion::ControlHandle::HAFT ||
                   (reverse_haft_ && reverse_haft_->Hovered() == Nerion::ControlHandle::HAFT)
               ? "grab"
               : nullptr;
}

bool DashboardRenderer::SurfaceHandleHover(SkSize size) {
    if (!haft_ || !camera_ || size.isEmpty()) {
        return false;
    }
    auto&                   g = surface_gesture_;
    const Nerion::PixelSize viewport{int(std::round(size.width())), int(std::round(size.height()))};
    const auto              point = g.handle_cursor_.value_or(glm::vec2(-1.f));
    using H                       = Nerion::ControlHandle;
    // At zero distance both pivot rings coincide. Prefer the active input
    // there, while the two stems and knobs remain separately pickable.
    if (!g.handle_capture_) {
        const auto dial = SurfaceDial(size);
        g.ring_hot_ = dial && g.handle_cursor_ && dial->Hit(point);
        g.reverse_handle_ = reverse_haft_ && PickReverseEnd(
                                                 *haft_,
                                                 *reverse_haft_,
                                                 *camera_,
                                                 viewport,
                                                 {point.x, point.y},
                                                 input_.surface_->second_);
    }
    auto update = [&](Nerion::Haft& h, bool reverse) {
        const bool selected = !g.ring_hot_ && g.reverse_handle_ == reverse;
        if (selected && g.handle_capture_) {
            const auto pivot =
                Screen(ClipTransform(size), reverse ? reverse_origin_ : handle_origin_, size);
            if (h.Active() == H::NONE && h.PointerDown(*camera_, viewport, {pivot.x, pivot.y})) {
                Invalidate(false);
            }
            return;
        }
        if (h.Active() != H::NONE && h.PointerUp()) {
            Invalidate(false);
        }
        const auto hover = selected ? point : glm::vec2(-1.e8f);
        if (h.PointerMove(*camera_, viewport, {hover.x, hover.y})) {
            Invalidate(false);
        }
    };
    update(*haft_, false);
    if (reverse_haft_) {
        update(*reverse_haft_, true);
    }
    return g.ring_hot_ || g.reverse_handle_ || haft_->Hovered() == H::HAFT;
}

std::optional<PlaneFrame> DashboardRenderer::CameraPlane() const {
    if (!input_.surface_source_ || !camera_) {
        return {};
    }
    const auto&      entry = entries_.at(input_.active_);
    const glm::dmat3 world(
        glm::mat3(Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_));
    if (!(std::abs(glm::determinant(world)) > 1.e-15)) {
        return {};
    }
    const auto axes = Nerion::Detail::CameraAxes(camera_->Pose());
    const auto inv  = glm::inverse(world);
    return OrientedPlane(
        input_.surface_source_->surface_->origin_,
        inv * glm::dvec3(axes[0]),
        inv * glm::dvec3(axes[1]));
}

std::optional<OrbitPose> DashboardRenderer::WorkplanePose() const {
    if (!input_.surface_ || !input_.surface_source_) {
        return {};
    }
    const auto& draft = *input_.surface_;
    auto        frame = draft.work_.Locked()
                            ? std::optional{draft.work_.OffsetFrame()}
                            : SelectionPlane(*input_.surface_source_->surface_, draft.op_);
    if (!frame) {
        return {};
    }
    const auto      plane = FreePlane(*frame);
    const auto&     entry = entries_.at(input_.active_);
    const glm::mat3 world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    if (std::abs(glm::determinant(world)) < 1.e-15f) {
        return {};
    }
    auto n = glm::normalize(glm::transpose(glm::inverse(world)) * glm::vec3(plane.normal_));
    auto x = glm::normalize(world * glm::vec3(plane.u_));
    return PlaneView({n.x, n.y, n.z}, {x.x, x.y, x.z});
}

std::array<std::string, 2> DashboardRenderer::LineReadout() const {
    if (!input_.surface_ || !input_.surface_source_) {
        return {};
    }
    const auto& draft = *input_.surface_;
    if (CircularTool(draft.op_.tool_)) {
        const auto& g = surface_gesture_;
        return CircularDimensions(draft.op_, draft.stroke_,
                                  draft.Support(*input_.surface_source_->surface_),
                                  g.StrokeCursor(draft.stroke_.axis_), g.arc_turn_.major_);
    }
    if (draft.op_.tool_ != Tool::LINE || draft.op_.path_.empty() || draft.FixKnifeStart()) {
        return {};
    }
    const auto& model  = *input_.surface_source_->surface_;
    const auto& lock   = draft.stroke_;
    auto        cursor = surface_gesture_.StrokeCursor(lock.axis_);
    if (surface_gesture_.spline_point_ && !lock.Locked()) {
        cursor.reset();
    }
    return LineDimensions(
        lock, draft.Support(model), draft.StrokeAnchor(), cursor);
}

std::string DashboardRenderer::SketchReadout() const {
    const auto& g = surface_gesture_;
    if (PickingExtrusion()) {
        const auto& start = input_.surface_->extrude_start_;
        const auto& from = start ? start : g.extrude_.down_;
        if (g.extrude_.point_ && from)
            return std::format("{:.3f} mm", glm::distance(*g.extrude_.point_, *from));
        return {};
    }
    if (DraggingPole() && g.pole_position_ && input_.surface_ && input_.surface_->curve_) {
        return std::format(
            "#{}   Δ {:.3f} mm",
            *g.pole_index_ + 1,
            glm::distance(input_.surface_->curve_->poles_[*g.pole_index_], *g.pole_position_));
    }
    if (input_.surface_ && input_.surface_->InsertingKnot() && g.hover_.parameter_)
        return std::format("u   {:.3f}%", 100. * *g.hover_.parameter_);
    if (BridgingCurve()) {
        const auto& draft = *input_.surface_;
        if (draft.pending_ && g.hover_.parameter_) {
            return std::format(
                "{}   u {:.3f}", draft.bridge_slot_ ? "B" : "A", *g.hover_.parameter_);
        }
        if (g.bridge_handle_ < 0) {
            return {};
        }
        const auto  slot = g.bridge_handle_ % 2;
        const auto& end  = draft.op_.bridge_->ends_[slot];
        return std::format(
            "{}   G{}   {} {:.3f}",
            slot ? "B" : "A",
            end.order_,
            g.bridge_handle_ < 2 ? "u" : "×",
            g.bridge_handle_ < 2 ? end.parameter_ : end.tension_);
    }
    if (!DrawingProfile() || !g.StrokeCursor(input_.surface_->stroke_.axis_)) {
        return {};
    }
    const auto& draft = *input_.surface_;
    if (draft.FixKnifeStart() && !g.spline_point_) {
        return Translate(g.snapped_ ? "@line" : "@cadKnifeStart");
    }
    if (draft.KnifeComplete() && !g.spline_point_) {
        return {};
    }
    if (CircularTool(draft.op_.tool_) && !draft.op_.path_.empty() && !g.spline_point_) {
        const auto& plane = draft.Support(*input_.surface_source_->surface_);
        auto pick = CircularTarget(draft.op_, draft.stroke_, plane,
                                   *g.StrokeCursor(draft.stroke_.axis_), g.arc_turn_.major_);
        if (!pick) return Translate("@cadNoArc");
        if (auto& arc = pick->arc_) {
            double radius = glm::length(arc->radial_);
            if (FullCircle(draft.op_.tool_))
                return std::format("Ø {:.3f} mm", 2. * radius);
            return std::format("R {:.2f}   {:.1f}°", radius, glm::degrees(arc->sweep_));
        }
    }
    if (g.object_snap_ && draft.PointStroke() && !draft.stroke_.Locked()) {
        const auto caption = [&] {
            switch (g.object_snap_->feature_) {
            case SnapFeature::VERTEX:   return "@point";
            case SnapFeature::CONTROL:  return "@cadControlPoint";
            case SnapFeature::CROSSING: return "@cadSnapCrossing";
            case SnapFeature::MIDPOINT: return "@cadSnapMiddle";
            case SnapFeature::EDGE:     return "@line";
            case SnapFeature::CURVE:    return "@cadCurve";
            case SnapFeature::FACE:     return "@face";
            case SnapFeature::CENTER:   return "@cadSnapCenter";
            }
            return "";
        }();
        auto feature = Translate(caption);
        if (draft.PlanarStroke()) {
            feature += " · 2D";
        }
        if (draft.op_.path_.empty()) {
            return feature;
        }
        auto d = *g.StrokeCursor(-1) - draft.StrokeAnchor();
        return std::format("{}   {:.2f} mm", feature, glm::length(d));
    }
    if (draft.PointStroke() && (!g.spline_point_ || draft.stroke_.Locked()) &&
        !draft.op_.path_.empty()) {
        const auto& plane = draft.Support(*input_.surface_source_->surface_);
        auto        last  = draft.StrokeAnchor();
        auto        axis  = draft.stroke_.axis_;
        auto        d     = draft.stroke_.Target(plane, last, *g.StrokeCursor(axis)) - last;
        if (axis >= 0) {
            return std::format("{}   {:.2f} mm", char('X' + axis), glm::dot(d, plane.Axis(axis)));
        }
        return std::format(
            "{:.2f} mm   {:.1f}°", glm::length(d), glm::degrees(std::atan2(d.y, d.x)));
    }
    if (draft.PointStroke() && g.spline_point_) {
        return std::format(
            "#{}   U {:.2f}   V {:.2f}   W {:.2f}",
            *g.spline_point_ + 1,
            g.cursor_->x,
            g.cursor_->y,
            g.height_);
    }
    if (!g.outline_) {
        return std::format("U {:.2f}   V {:.2f}", g.cursor_->x, g.cursor_->y);
    }
    const auto& p = *g.outline_;
    if (input_.surface_->op_.tool_ == Tool::RECTANGLE) {
        if (draft.rectangle_ == RectangleMode::THREE_POINT && !g.rectangle_end_)
            return std::format("{:.2f} mm   {:.1f}°", p.width_, p.angle_);
        return std::format("{:.2f} × {:.2f} mm", p.width_, p.height_);
    }
    if (input_.surface_->op_.tool_ == Tool::HEXAGON) {
        return std::format("Ø {:.2f}   {:.1f}°", p.width_, p.angle_);
    }
    return std::format("Ø {:.2f} mm", p.width_);
}

bool DashboardRenderer::ToggleStrokeReference() {
    auto& g = surface_gesture_;
    if (!DrawingProfile() || g.press_ || !input_.surface_->PointStroke()) {
        return false;
    }
    if (g.cursor_ && (g.snapped_ || g.spline_point_) && g.reference_ != g.StrokeCursor(-1)) {
        g.reference_ = g.StrokeCursor(-1);
    } else if (g.reference_) {
        g.reference_.reset();
    } else {
        return false;
    }
    DrawProfile();
    return true;
}

bool DashboardRenderer::SurfacePointer(const UI::PointerEvent& event, SkSize size) {
    using Type = UI::PointerEvent::Type;
    if (!input_.surface_ || input_.tool_ == ViewportTool::HAND ||
        input_.tool_ == ViewportTool::MEASURE || !camera_ || size.isEmpty()) {
        return false;
    }
    auto& g   = surface_gesture_;
    auto  bus = events_.lock();
    if (!bus) {
        return false;
    }
    const auto send = ActionPublisher(bus);
    if (event.type_ == Type::CONTEXT_MENU) {
        if (auto command = SurfaceContext(*input_.surface_)) {
            send(*command, 0);
            return true;
        }
    }
    if (input_.surface_->more_) {
        if (event.type_ == Type::DOWN) {
            send(Command::SURFACE_MORE, 0);
        }
        return event.type_ == Type::DOWN;
    }
    if (input_.surface_->finder_) {
        if (event.type_ == Type::DOWN) {
            send(Command::SURFACE_FIND, 0);
        }
        return event.type_ == Type::DOWN;
    }
    if (PickingExtrusion()) {
        auto& pointer = g.extrude_;
        if (event.type_ == Type::CANCEL) {
            pointer = {};
            DrawSurface();
            Invalidate(false);
            return true;
        }
        if (event.button_ != UI::PointerEvent::Button::PRIMARY ||
            (event.type_ != Type::MOVE && event.type_ != Type::DOWN &&
             !(event.type_ == Type::UP && pointer.press_))) return false;
        const auto& draft = *input_.surface_;
        const glm::vec2 cursor(event.x_, event.y_);
        if (event.type_ == Type::DOWN) pointer = {};
        glm::dvec3 local{};
        pointer.point_.reset();
        if (MeasureHit({event.x_, event.y_}, size, event.control_, &local)) {
            pointer.point_ = local;
        } else if (input_.surface_source_ && size_t(input_.active_) < entries_.size() &&
                   entries_[input_.active_].root_) {
            const auto& entry = entries_[input_.active_];
            const auto clip = ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) *
                              entry.residual_;
            const auto& anchor = draft.extrude_start_ ? draft.extrude_start_ :
                                 pointer.down_ ? pointer.down_ : draft.extrude_pivot_;
            pointer.point_ = ExtrudeCanvasPoint(
                draft.work_, CameraPlane(), input_.surface_source_->surface_->origin_, anchor,
                clip, {size.width(), size.height()}, cursor, draft.grid_, draft.view_.Step());
        }
        if (event.type_ == Type::DOWN)
            pointer.Press(cursor, draft.extrude_pick_ == ExtrudePick::FREE && !draft.extrude_start_);
        SurfacePick pick;
        if (event.type_ == Type::UP) {
            const auto result = pointer.Release(cursor);
            pick.extrude_from_ = result.from_;
            pick.extrude_point_ = result.to_;
        }
        DrawSurface();
        Invalidate(false);
        if (pick.extrude_point_) bus->Publish(pick);
        return true;
    }
    if (input_.surface_->InCut()) {
        const glm::vec2 cursor(event.x_, event.y_);
        const bool primary = event.button_ == UI::PointerEvent::Button::PRIMARY && !event.control_;
        if (event.type_ == Type::MOVE) {
            auto hit = HitSurfacePart(cursor, size);
            if (g.hover_ != hit) {
                g.hover_ = hit;
                DrawSurface();
                Invalidate(false);
            }
        } else if (primary && event.type_ == Type::DOWN && !input_.surface_->accept_) {
            auto hit = HitSurfacePart(cursor, size);
            if (hit.parameter_ || hit.domain_ != Domain::AUTO) {
                hit.toggle_ = event.extend_selection_;
                g.hover_    = {};
                bus->Publish(hit);
            }
        }
        return primary;
    }
    if (input_.surface_->op_.bridge_ && !input_.surface_->pending_) {
        const auto& op     = input_.surface_->op_;
        const auto& source = *input_.surface_source_->surface_;
        const auto& entry  = entries_[input_.active_];
        const auto  clip =
            ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
        const glm::vec2 cursor(event.x_, event.y_);
        if (g.press_ && g.bridge_handle_ >= 0) {
            const int  index = g.bridge_handle_;
            const int  slot  = index % 2;
            const auto command =
                index < 2 ? (slot ? Command::SURFACE_BRIDGE_B : Command::SURFACE_BRIDGE_A)
                          : (slot ? Command::SURFACE_TENSION_B : Command::SURFACE_TENSION_A);
            if (event.type_ == Type::MOVE || event.type_ == Type::UP ||
                event.type_ == Type::CANCEL) {
                double     value = g.start_;
                const auto delta = cursor - *g.press_;
                if (event.type_ != Type::CANCEL && (g.dragging_ || glm::length(delta) >= 2.f)) {
                    g.dragging_       = true;
                    const float scale = event.extend_selection_ ? .1f : 1.f;
                    if (index < 2) {
                        auto hit = PickCurve(
                            source.curves_,
                            clip,
                            size,
                            *g.press_ + scale * delta,
                            !event.extend_selection_,
                            op.ids_[slot]);
                        value = hit.parameter_.value_or(value);
                    } else {
                        value += scale * glm::dot(delta, g.gradient_);
                    }
                }
                if (g.dragging_ && std::isfinite(value)) {
                    send(command, int(std::round(std::clamp(value, 0., 5.) * 1000)));
                }
                if (event.type_ != Type::MOVE) {
                    g.press_.reset();
                    g.dragging_      = false;
                    g.bridge_handle_ = -1;
                    send(Command::SURFACE_END, 0);
                }
                return true;
            }
            return false;
        }
        if ((event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY) ||
            event.type_ == Type::MOVE) {
            int   hot  = -1;
            float best = 10.f;
            if (auto handles = BridgeHandles(source, op)) {
                for (int i : {0, 1}) {
                    const auto& h   = (*handles)[i];
                    const auto& end = op.bridge_->ends_[i];
                    const auto  p   = Screen(clip, h.point_, size);
                    const auto  tip = Screen(clip, h.Tip(end), size);
                    for (int j : {0, 1}) {
                        if (j && (!end.order_ || glm::distance(p, tip) < 6)) {
                            continue;
                        }
                        const auto distance = glm::distance(cursor, j ? tip : p);
                        if (distance < best) {
                            hot      = i + j * 2;
                            best     = distance;
                            g.start_ = float(j ? end.tension_ : end.parameter_);
                            if (j) {
                                g.gradient_ = (tip - p) * g.start_ / glm::dot(tip - p, tip - p);
                            }
                        }
                    }
                }
            }
            if (hot != g.bridge_handle_) {
                g.bridge_handle_ = hot;
                DrawSurface();
            }
            if (event.type_ == Type::DOWN && hot >= 0) {
                g.press_    = cursor;
                g.dragging_ = false;
                send(Command::SURFACE_DRAG, 0);
                return true;
            }
        }
    }
    if (event.type_ == Type::CANCEL) {
        const bool drag    = g.dragging_ || g.moving_tool_;
        const bool pending = g.press_.has_value();
        g                  = {};
        SurfaceHandleHover(size);
        if (drag) {
            send(Command::SURFACE_CANCEL, 0);
        } else if (pending) {
            send(Command::SURFACE_END, 0);
        } else {
            DrawSurface();
        }
        return false;
    }
    const glm::vec2 cursor(event.x_, event.y_);
    if (input_.surface_->curve_change_) {
        return event.type_ == Type::DOWN || event.type_ == Type::UP;
    }
    if (g.pole_index_ && g.press_ && input_.surface_->curve_) {
        if (event.type_ == Type::CONTEXT_MENU) {
            g = {};
            DrawSurface();
            return true;
        }
        if (event.type_ != Type::MOVE && event.type_ != Type::UP) {
            return true;
        }
        const auto& draft = *input_.surface_;
        const auto& model = *input_.surface_source_->surface_;
        const auto& entry = entries_[input_.active_];
        const auto  clip =
            ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
        const auto index = *g.pole_index_;
        const auto pole  = draft.curve_->poles_[index];
        // Work on the plane through the pole and preserve the grab offset.
        auto move = [&](PlaneFrame frame) -> std::optional<glm::dvec3> {
            frame.origin_    = model.origin_ + pole;
            const auto plane = FreePlane(frame);
            auto       hit   = [&](glm::vec2 p) {
                return SketchHit(
                    plane, model.origin_, clip, {size.width(), size.height()}, p, false, false);
            };
            const auto a = hit(*g.press_), b = hit(cursor);
            if (!a || !b) {
                return {};
            }
            auto delta = *b - *a;
            if (event.extend_selection_) {
                delta *= .1;
            }
            if (event.control_ || draft.grid_) {
                delta = glm::round(delta / draft.view_.Step()) * draft.view_.Step();
            }
            return pole + delta.x * frame.u_ + delta.y * frame.v_;
        };
        g.pole_position_.reset();
        g.pole_preview_.clear();
        if (glm::distance(*g.press_, cursor) >= 3.f) {
            auto position = draft.work_.Locked() ? move(draft.work_.OffsetFrame()) : std::nullopt;
            if (!position) {
                if (auto plane = CameraPlane()) {
                    position = move(*plane);
                }
            }
            if (position && glm::distance(*position, pole) > 1.e-8) {
                SurfaceOperation op{
                    Tool::MOVE_POLE, Domain::POINT, 0, {draft.curve_->id_, index}
                };
                op.pole_        = position;
                g.pole_preview_ = PreviewPole(model, op);
                if (!g.pole_preview_.empty()) {
                    g.pole_position_ = position;
                }
            }
        }
        if (event.type_ == Type::UP) {
            SurfacePick hit;
            hit.id_            = draft.curve_->id_;
            hit.pole_index_    = index;
            hit.pole_position_ = g.pole_position_;
            // Hold the last preview until the worker returns the new snapshot.
            g.press_.reset();
            bus->Publish(hit);
            if (!input_.surface_ || !input_.surface_->curve_change_) {
                g = {};
                DrawSurface();
            }
        } else {
            DrawSurface();
        }
        return true;
    }
    if (input_.surface_->pending_ && (input_.surface_->InsertingKnot() ||
                                     SurfaceOperation{*input_.surface_->pending_}.CurveEdit() ||
                                     input_.surface_->pending_ == Tool::TANGENT_ARC)) {
        if (event.type_ != Type::DOWN && event.type_ != Type::MOVE) {
            return false;
        }
        if (event.type_ == Type::DOWN && event.button_ != UI::PointerEvent::Button::PRIMARY) {
            return false;
        }
        const auto& entry  = entries_[input_.active_];
        const auto& curves = input_.surface_source_->surface_->curves_;
        const auto  clip =
            ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
        auto query = input_.surface_->view_.faces_ && !input_.surface_->view_.xray_
                         ? Picking(size, input_)
                         : nullptr;
        const bool knot = input_.surface_->InsertingKnot();
        SurfacePick hit;
        if (input_.surface_->view_.curves_) {
            hit = knot ? ProjectKnot(curves, clip, {size.width(), size.height()}, cursor,
                                     input_.surface_->curve_->id_, query.get())
                       : PickCurve(curves, clip, size, cursor, input_.surface_->op_.bridge_.has_value() ||
                                   input_.surface_->pending_ == Tool::TANGENT_ARC, {}, query.get());
        }
        if (event.type_ == Type::DOWN) {
            if (hit.parameter_) {
                bus->Publish(hit);
            }
            return true;
        }
        if (((knot || input_.surface_->op_.bridge_) && hit.parameter_ != g.hover_.parameter_) ||
            hit.id_ != g.hover_.id_ ||
            hit.parameter_.has_value() != g.hover_.parameter_.has_value()) {
            g.hover_ = hit;
            DrawSurface();
        }
        return false;
    }
    if (DrawingProfile()) {
        if ((event.type_ == Type::DOWN && event.button_ != UI::PointerEvent::Button::PRIMARY) ||
            (event.type_ == Type::UP && !g.press_) ||
            (event.type_ != Type::DOWN && event.type_ != Type::MOVE && event.type_ != Type::UP)) {
            return false;
        }
        const auto& entry   = entries_[input_.active_];
        const auto& model   = *input_.surface_source_->surface_;
        const auto& op      = input_.surface_->op_;
        const auto& support = input_.surface_->Support(model);
        auto        clip =
            ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
        const glm::dvec2 extent(size.width(), size.height());
        const bool       stroke  = input_.surface_->PointStroke();
        const auto&      options = input_.surface_->view_;
        const bool       edges   = options.edges_ && input_.surface_->wire_;
        const bool       curves  = options.curves_ && options.curve_points_;
        const bool       grid    = (!stroke && event.control_) || input_.surface_->grid_;
        const bool       snap    = input_.surface_->snap_ || (stroke && event.control_);
        g.object_snap_.reset();
        g.height_    = 0.;
        g.axis_hits_ = {};
        std::optional<SketchPlane> raised;
        if (input_.surface_->PointStroke() && !op.path_.empty()) {
            const auto last = input_.surface_->StrokeAnchor();
            for (int i = 0; i < 3; ++i) {
                g.axis_hits_[i] = StrokeAxisHit(
                    support, model.origin_, clip, extent, cursor, last, i, grid, options.Step());
            }
            g.height_ = g.press_ && g.spline_point_ && *g.spline_point_ < op.path_.size()
                            ? op.StrokePoint(*g.spline_point_).z
                        : input_.surface_->PlanarStroke() ? 0.
                                                          : input_.surface_->spline_.level_;
            if (g.height_ != 0.) {
                raised = SketchPlane{
                    support.origin_ + g.height_ * support.normal_,
                    support.u_,
                    support.v_,
                    support.normal_,
                    support.size_,
                    {}};
            }
        }
        const auto& plane = raised ? *raised : support;
        g.cursor_         = SketchHit(
            plane,
            model.origin_,
            clip,
            extent,
            cursor,
            grid,
            snap && (!stroke || edges),
            options.Step());
        if (input_.surface_->PointStroke()) {
            const auto& lock = input_.surface_->stroke_;
            if (!g.press_) {
                g.spline_point_.reset();
                float distance = 8.f;
                for (size_t i = 0; !lock.Locked() && i < op.path_.size(); ++i) {
                    auto  p = Screen(clip, support.Point3(op.StrokePoint(i)) - model.origin_, size);
                    float delta = glm::distance(p, cursor);
                    if (delta < distance) {
                        distance        = delta;
                        g.spline_point_ = i;
                    }
                }
            }
            if (event.type_ == Type::DOWN) {
                g.press_ = cursor;
            }
            if (g.spline_point_ && *g.spline_point_ >= op.path_.size()) {
                g = {};
                DrawProfile();
                return true;
            }
            if (g.spline_point_ && (!g.press_ || glm::distance(cursor, *g.press_) < 2.f)) {
                g.cursor_ = op.path_[*g.spline_point_];
                g.height_ = op.StrokePoint(*g.spline_point_).z;
            } else if (g.cursor_ && event.extend_selection_ && !op.path_.empty()) {
                const auto reference =
                    g.spline_point_ ? op.path_[*g.spline_point_] : glm::dvec2(input_.surface_->StrokeAnchor());
                auto d             = glm::abs(*g.cursor_ - reference);
                int  axis          = d.x > d.y ? 1 : 0;
                (*g.cursor_)[axis] = reference[axis];
            }
            g.snapped_          = false;
            const bool autoSnap = g.cursor_ && !g.spline_point_ && !lock.Locked() && snap && !grid;
            if (autoSnap && options.axes_ && !op.path_.empty() && !input_.surface_->FixKnifeStart()) {
                for (int i : {0, 1}) {
                    auto snapped = *g.cursor_;
                    snapped[i]   = input_.surface_->StrokeAnchor()[i];
                    if (glm::distance(
                            Screen(clip, plane.Point(snapped) - model.origin_, size), cursor) <
                        5.f) {
                        *g.cursor_ = snapped;
                    }
                }
            }
            if (autoSnap && !event.extend_selection_ && !op.knife_) {
                auto project = [&](glm::dvec2 uv) {
                    return glm::dvec2(Screen(clip, plane.Point(uv) - model.origin_, size));
                };
                if (options.axes_ && g.reference_ &&
                    std::abs(g.reference_->z - g.height_) < 1.e-7) {
                    for (int i : {0, 1}) {
                        auto aligned = *g.cursor_;
                        aligned[i]   = (*g.reference_)[i];
                        if (glm::distance(project(aligned), glm::dvec2(cursor)) < 6.) {
                            g.cursor_  = aligned;
                            g.snapped_ = true;
                        }
                    }
                }
                // Construct the depth query lazily, only for nearby anchors.
                decltype(Picking(size, input_)) query;
                auto                            visible = [&](glm::dvec3 p) {
                    if (!options.faces_ || options.xray_) {
                        return true;
                    }
                    if (!query) {
                        query = Picking(size, input_);
                    }
                    return query && query->Visible(p - model.origin_);
                };
                if (op.plane_) {
                    g.object_snap_ = FindStrokeSnap(
                        model,
                        clip,
                        extent,
                        cursor,
                        visible,
                        edges,
                        curves,
                        options.controls_ && input_.surface_->wire_);
                    if (!g.object_snap_ && options.faces_ && options.face_points_) {
                        if (!query) {
                            query = Picking(size, input_);
                        }
                        if (query) {
                            auto triangle = query->Select(2, cursor);
                            if (!triangle.empty()) {
                                g.object_snap_ = g.face_snap_.Hit(
                                    model, triangle.front(), clip, extent, cursor, visible);
                                // A free point projected off the face would no longer
                                // be under the pointer. Keep only discrete anchors in 2D.
                                if (g.object_snap_ &&
                                    g.object_snap_->feature_ == SnapFeature::FACE &&
                                    input_.surface_->PlanarStroke()) {
                                    g.object_snap_.reset();
                                }
                            }
                        }
                    }
                    if (g.object_snap_) {
                        const auto target =
                            g.object_snap_->OnSupport(support, input_.surface_->PlanarStroke());
                        g.cursor_  = glm::dvec2(target);
                        g.height_  = target.z;
                        g.snapped_ = true;
                    }
                } else if (curves) {
                    if (auto point = SnapStroke(
                            model.sections_,
                            plane,
                            cursor,
                            project,
                            visible,
                            DrawingJunctions(model))) {
                        g.cursor_  = point;
                        g.snapped_ = true;
                    } else if (!model.curves_.empty()) {
                        // Refine the projected hit on the exact spline. In particular,
                        // never close a profile onto a tessellated chord.
                        auto hit = PickCurve(model.curves_, clip, size, cursor, false);
                        if (hit.parameter_) {
                            auto uv = StrokeProjection(
                                model, hit.id_, *hit.parameter_, plane, *g.cursor_);
                            if (uv && glm::distance(project(*uv), glm::dvec2(cursor)) < 6. &&
                                visible(plane.Point(*uv))) {
                                g.cursor_  = uv;
                                g.snapped_ = true;
                            }
                        }
                    }
                }
            }
            // Use the original support, even while the candidate has new face IDs.
            if (!raised && !op.plane_ && snap && edges &&
                (!g.spline_point_ || (g.press_ && glm::distance(cursor, *g.press_) >= 2.f))) {
                if (op.knife_ && (grid || lock.Locked())) {
                    auto anchor = op.path_.empty() ? glm::dvec3{} : input_.surface_->StrokeAnchor();
                    if (auto edge = KnifeBoundaryHit(model, op, plane, lock, anchor, clip, extent, cursor)) {
                        if (lock.axis_ >= 0) g.axis_hits_[lock.axis_] = glm::dvec3(*edge, 0.);
                        else g.cursor_ = *edge;
                        g.snapped_ = true;
                    }
                } else if (g.cursor_ && !grid && !lock.Locked()) {
                    if (auto edge = BoundarySnap(model, op, *g.cursor_);
                        edge && glm::distance(Screen(clip, plane.Point(*edge) - model.origin_, size),
                                              cursor) < 7.f) {
                        g.cursor_  = *edge;
                        g.snapped_ = true;
                    }
                }
            }
            if (op.tool_ == Tool::CENTER_ARC && op.path_.size() == 2 && !g.spline_point_ &&
                lock.values_[1].empty()) {
                if (auto p = g.StrokeCursor(lock.axis_)) {
                    auto a = op.StrokePoint(0);
                    g.arc_turn_.Follow(op.StrokePoint(1) - a, *p - a);
                }
            }
            if (event.type_ == Type::UP) {
                SurfacePick hit{op.domain_, op.piece_, op.plane_ ? 0u : op.ids_.front()};
                hit.close_stroke_ = g.spline_point_ == 0 && op.path_.size() >= 3 &&
                                    glm::distance(cursor, *g.press_) < 2.f;
                hit.stroke_index_ = g.spline_point_;
                hit.object_snap_  = g.object_snap_.has_value() && !input_.surface_->PlanarStroke();
                if (auto point = g.StrokeCursor(lock.axis_); point && lock.Valid()) {
                    if (!g.spline_point_ && !op.path_.empty()) {
                        if (CircularTool(op.tool_)) {
                            auto pick = CircularTarget(op, lock, support, *point, g.arc_turn_.major_);
                            if (pick) {
                                point = pick->point_;
                                hit.flip_arc_ = pick->flip_;
                            } else {
                                point.reset();
                            }
                        } else {
                            point = lock.Target(support, input_.surface_->StrokeAnchor(), *point);
                        }
                    }
                    if (point) {
                        hit.point_  = glm::dvec2(*point);
                        hit.height_ = point->z;
                    }
                }
                g.axis_hits_ = {};
                g.press_.reset();
                g.spline_point_.reset();
                g.cursor_.reset();
                if (hit.point_) {
                    bus->Publish(hit);
                } else {
                    DrawProfile();
                }
                return true;
            }
            DrawProfile();
            return g.press_.has_value();
        }
        if (op.Stroke()) {
            if (event.type_ == Type::DOWN) {
                g.press_ = cursor;
            }
            if (g.cursor_ && event.extend_selection_ && !op.path_.empty()) {
                auto delta = *g.cursor_ - op.path_.back();
                if (std::abs(delta.x) > std::abs(delta.y)) {
                    g.cursor_->y = op.path_.back().y;
                } else {
                    g.cursor_->x = op.path_.back().x;
                }
            }
            if (event.type_ == Type::UP) {
                g.press_.reset();
                SurfacePick hit{op.domain_, op.piece_, op.plane_ ? 0u : op.ids_.front()};
                hit.point_ = g.cursor_;
                if (g.cursor_) {
                    bus->Publish(hit);
                } else {
                    send(Command::SURFACE_END, 0);
                }
                return true;
            }
            DrawProfile();
            return event.type_ == Type::DOWN || g.press_.has_value();
        }
        g.outline_.reset();
        if (event.type_ == Type::DOWN && g.cursor_) {
            g.press_  = cursor;
            g.second_ = g.anchor_.has_value();
            if (!g.anchor_) {
                g.anchor_ = g.cursor_;
            }
        }
        if (g.anchor_ && g.cursor_) {
            g.outline_ = TraceProfile(op.tool_, *g.anchor_, *g.cursor_, event.extend_selection_,
                                      input_.surface_->rectangle_, g.rectangle_end_);
            if (op.tool_ == Tool::HEXAGON) {
                if (input_.surface_->vertical_) {
                    g.outline_->angle_ += 90.;
                }
                if (input_.surface_->circumscribed_) {
                    g.outline_->angle_ += 180. / op.sides_;
                    g.outline_->width_ /= std::cos(glm::radians(180. / op.sides_));
                    g.outline_->height_ = g.outline_->width_;
                }
            }
        }
        if (event.type_ == Type::UP) {
            if (g.FinishProfile(op.tool_, input_.surface_->rectangle_, cursor)) {
                SurfacePick result{
                    op.domain_, op.piece_, op.plane_ ? 0u : op.ids_.front(), false, g.outline_};
                g = {};
                bus->Publish(result);
                return true;
            }
        }
        DrawProfile();
        if (event.type_ == Type::UP) {
            send(Command::SURFACE_END, 0);
        }
        return event.type_ != Type::MOVE || g.press_.has_value();
    }
    if (g.moving_tool_ && g.press_ && input_.surface_->motion_ &&
        (event.type_ == Type::MOVE || event.type_ == Type::UP)) {
        const auto kind = input_.surface_->motion_->kind_;
        if (g.dragging_ || glm::distance(cursor, *g.press_) >= 2.f) {
            const auto point = handle_motion_.Move({cursor.x, cursor.y}, event.extend_selection_);
            float      value =
                g.start_ + glm::dot(glm::vec2(point.x_, point.y_) - *g.press_, g.gradient_);
            if (event.control_) {
                float increment = kind == Tool::SCALE    ? .1f
                                  : kind == Tool::ROTATE ? 5.f
                                                         : float(input_.surface_->view_.Step());
                value           = std::round(value / increment) * increment;
            }
            if (kind == Tool::SCALE) {
                value = std::max(.001f, value);
            }
            if (std::isfinite(value)) {
                g.dragging_ = true;
                send(
                    Command::SURFACE_DRAG,
                    int(std::round(std::clamp(value, -1.e6f, 1.e6f) * 1000)));
            }
        }
        if (event.type_ == Type::UP) {
            const bool applied = g.dragging_;
            g.press_.reset();
            g.moving_tool_ = g.dragging_ = false;
            send(applied ? Command::SURFACE_ACCEPT : Command::SURFACE_END, 0);
        }
        return true;
    }
    if (input_.surface_->InBoolean() && event.type_ == Type::MOVE && !g.press_) {
        const auto& draft = *input_.surface_;
        int hot = -1;
        if (draft.HasOperands() && !draft.pending_ && !draft.accept_ && !event.extend_selection_) {
            const auto& entry = entries_[input_.active_];
            const auto clip = ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) *
                              entry.residual_;
            if (auto frame = BooleanFrame::Project(*input_.surface_source_->surface_,
                                                   draft.op_, clip, {size.width(), size.height()})) {
                hot = frame->Hit(cursor);
            }
        }
        if (g.boolean_hover_ != hot) {
            g.boolean_hover_ = hot;
            DrawBooleanAxes();
            Invalidate(false);
        }
        if (hot >= 0 && !event.control_ && event.button_ == UI::PointerEvent::Button::PRIMARY) {
            return true;
        }
    }
    if (input_.surface_->InBoolean() && event.type_ == Type::DOWN &&
        event.button_ == UI::PointerEvent::Button::PRIMARY && !event.control_) {
        const auto& draft = *input_.surface_;
        if (draft.accept_) {
            return true;
        }
        if (draft.HasOperands() && !draft.pending_ && !event.extend_selection_) {
            const auto& entry = entries_[input_.active_];
            const auto  clip  = ClipTransform(size) * Nerion::Detail::LocalTransform(*entry.root_) *
                              entry.residual_;
            auto frame = BooleanFrame::Project(
                *input_.surface_source_->surface_, draft.op_, clip, {size.width(), size.height()});
            if (frame) {
                int  axis   = frame->Hit(cursor);
                auto motion = draft.motion_.value_or(ToolMotion{});
                if (draft.motion_ || axis >= 0) {
                    if (axis < 0 || motion.kind_ != Tool::MOVE) {
                        axis = motion.axis_;
                    }
                    g.moving_tool_ = true;
                    g.dragging_    = false;
                    g.start_       = motion.value_;
                    g.press_       = cursor;
                    g.gradient_    = frame->Drag(axis, motion.kind_, cursor);
                    handle_motion_.Start({cursor.x, cursor.y});
                    send(Command::SURFACE_BOOL_GRAB, axis);
                    return true;
                }
            }
        }
        if (draft.motion_) {
            return true;
        }
        auto hit = HitSurfacePart(cursor, size);
        if (hit.domain_ == Domain::BODY) {
            hit.toggle_ = event.extend_selection_;
            bus->Publish(hit);
        }
        // Keep the preview live on an empty click. Enter or right-click commits.
        return true;
    }
    if (input_.surface_->picking_extrude_targets_ && event.type_ == Type::DOWN &&
        event.button_ == UI::PointerEvent::Button::PRIMARY) {
        auto hit = HitSurfacePart(cursor, size);
        if (hit.domain_ == Domain::BODY) {
            hit.toggle_ = event.extend_selection_;
            bus->Publish(hit);
        }
        return true;
    }
    if (event.type_ == Type::MOVE && !g.press_) {
        g.handle_cursor_ = cursor;
        if (SurfaceHandleHover(size)) {
            if (g.hover_ != SurfacePick{}) {
                g.hover_ = {};
                DrawSurface();
            }
            // Suppress picking through a handle without swallowing orbit drags.
            return event.button_ == UI::PointerEvent::Button::PRIMARY && !event.control_;
        }
    }
    const bool startingStroke =
        input_.surface_->pending_ == Tool::LINE || input_.surface_->pending_ == Tool::SPLINE ||
        (input_.surface_->pending_ && CircularTool(*input_.surface_->pending_));
    if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY &&
        (!event.control_ || startingStroke)) {
        g.press_         = cursor;
        g.dragging_      = false;
        g.handle_cursor_ = cursor;
        bool handle      = SurfaceHandleHover(size);
        if (handle && g.ring_hot_) {
            if (auto dial = SurfaceDial(size)) {
                const auto& draft = *input_.surface_;
                g.ring_capture_ = g.handle_capture_ = true;
                const double aspect = double(size.width()) / size.height();
                if (draft.op_.tool_ == Tool::ANGLED) {
                    g.turn_.StartAngle(dial->center_, cursor, draft.op_.secondary_, aspect);
                } else {
                    g.turn_.Start(dial->center_, cursor, std::abs(draft.op_.amount_),
                                  draft.RingDistance(), aspect);
                }
                return true;
            }
        }
        const bool adding = event.extend_selection_ && input_.surface_->SelectingRegions();
        if ((!input_.surface_->Active() || input_.surface_->matching_ || adding) &&
            (!handle || event.extend_selection_)) {
            auto hit = HitSurfacePart(cursor, size);
            if (adding && !hit.region_) {
                g.press_.reset();
                return true;
            }
            if (hit.pole_index_) {
                g.pole_index_ = hit.pole_index_;
                g.hover_      = hit;
                DrawSurface();
                return true;
            }
            if (!input_.surface_->matching_) {
                g.triangle_ = g.hit_triangle_;
                g.grip_     = g.hit_point_;
            }
            if (hit.region_ && g.hit_point_) {
                auto& model = *entries_[input_.active_].version_->surface_;
                hit.point_  = model.Regions()[hit.id_].plane_.Local(
                    glm::dvec3(*g.hit_point_) + model.origin_);
            }
            hit.toggle_         = event.extend_selection_;
            const bool matching = input_.surface_->matching_;
            bus->Publish(hit);
            // Starting a drawing tool before selecting its plane uses the first press
            // as its center/corner. Keep the same capture through the release.
            if (DrawingProfile()) {
                g.press_.reset();
                return SurfacePointer(event, size);
            }
            if (matching || hit.toggle_ ||
                (hit.domain_ == Domain::AUTO && !hit.region_ && !hit.parameter_) || !haft_) {
                g.press_.reset();
                return true;
            }
            // Publishing the selection may have rebound the canvas. Restore
            // the original press so the first drag still reaches the new handle.
            g.press_ = g.handle_cursor_ = cursor;
        } else if (!handle) {
            g.press_.reset();
            send(Command::SURFACE_ACCEPT, 0);
            return true;
        }
        // Direct selection and grabbing an existing handle must share units and projection.
        g.reverse_handle_ = handle && reverse_haft_ && g.reverse_handle_;
        const auto& draft = *input_.surface_;
        // A two-ended grip chooses its own field. Single blend handles
        // follow the active dimension, locked for this entire gesture.
        g.secondary_drag_ =
            reverse_haft_ ? g.reverse_handle_ && !draft.symmetric_
                          : handle && draft.SecondaryGrip();
        g.travel_.reset();
        g.initial_span_ = draft.op_.amount_ + draft.op_.secondary_;
        if (haft_) {
            const auto pivot = g.reverse_handle_ ? reverse_origin_ : handle_origin_;
            const auto axis  = (g.reverse_handle_ ? -1.f : 1.f) * LeverAxis(pivot);
            const auto clip  = ClipTransform(size);
            const auto base  = Screen(clip, pivot, size);
            const auto d     = Screen(clip, pivot + axis, size) - base;
            if (draft.offset_guide_ || draft.op_.TwoSided() || draft.op_.tool_ == Tool::PUSH || draft.op_.Primitive() ||
                draft.op_.profile_) {
                const glm::dmat4 projection(clip);
                g.travel_ = AxisTravel::Project(projection * glm::dvec4(pivot, 1.),
                                                projection * glm::dvec4(axis, 0.),
                                                {size.width(), size.height()});
            }
            g.gradient_      = {0.f, -.1f};
            if (glm::length(d) > .0001f) {
                const auto dir = glm::normalize(d);
                g.gradient_    = dir / glm::length(d);
                if (!draft.SignedBlendGrip() && ChamferDistance(draft.op_.tool_, g.secondary_drag_))
                    g.gradient_ *= -1.f;
                if ((g.secondary_drag_ && draft.op_.tool_ == Tool::ANGLED) ||
                    IsAngle(input_.surface_->op_.tool_) ||
                    IsPercentage(input_.surface_->op_.tool_)) {
                    g.gradient_ = dir * .5f;
                }
                if (input_.surface_->op_.tool_ == Tool::SCALE ||
                    input_.surface_->op_.tool_ == Tool::WEIGHT) {
                    g.gradient_ = dir * .01f;
                }
            }
        }
        g.handle_capture_ = handle;
        if (handle) {
            SurfaceHandleHover(size);
        }
        g.start_ = draft.GripValue(g.secondary_drag_);
        if (input_.surface_->op_.tool_ == Tool::SCALE && !g.start_) {
            g.start_ = 1;
        }
        handle_motion_.Start({cursor.x, cursor.y});
        return true;
    }
    if (g.press_ && (event.type_ == Type::MOVE || event.type_ == Type::UP)) {
        const auto& limit = input_.surface_->drag_limit_;
        if (g.ring_capture_) {
            g.handle_cursor_ = cursor;
            if (g.dragging_ || glm::distance(cursor, *g.press_) >= 3.f) {
                std::optional<double> stop;
                if (limit && limit->second_ && limit->bound_ && !input_.surface_->running_)
                    stop = limit->anchor_;
                const double amount = g.turn_.Move(cursor, event.extend_selection_, event.control_, stop);
                const int ticks = int(std::round(amount * 1000.));
                if (ticks != std::round(input_.surface_->RingDistance() * 1000.)) {
                    if (!g.dragging_) {
                        g.dragging_ = true;
                        send(Command::SURFACE_INPUT, SurfaceDraft::kContactRing);
                    }
                    send(Command::SURFACE_SECOND, ticks);
                }
            }
            if (event.type_ == Type::UP) {
                const bool moved = g.dragging_;
                g.press_.reset();
                g.ring_capture_ = g.handle_capture_ = g.dragging_ = false;
                SurfaceHandleHover(size);
                if (moved) send(Command::SURFACE_END, 0);
            }
            return true;
        }
        const bool  second =
            g.secondary_drag_ && input_.surface_->op_.Paired() && !input_.surface_->symmetric_;
        const bool stopped =
            limit && limit->second_ == second && limit->bound_ && !input_.surface_->running_;
        if (stopped) {
            // Geometry may have finished while the pointer was stationary.
            // Apply the very next delta relative to the accepted position.
            if (g.travel_) g.travel_->Rebase(limit->anchor_ - g.start_);
            g.start_ = float(limit->anchor_);
            handle_motion_.Rebase({g.press_->x, g.press_->y});
        }
        auto p           = handle_motion_.Move({cursor.x, cursor.y}, event.extend_selection_);
        g.handle_cursor_ = cursor;
        // A short flick can deliver the final displacement only on release.
        if (g.dragging_ || glm::distance(cursor, *g.press_) >= 3) {
            g.dragging_ = true;
            if (!g.handle_capture_ && haft_) {
                g.handle_capture_ = true;
                SurfaceHandleHover(size);
            }
            const auto pixels = glm::vec2(p.x_, p.y_) - *g.press_;
            float amount = g.start_ + (g.travel_ ? float(g.travel_->Distance(pixels))
                                                : glm::dot(pixels, g.gradient_));
            if (event.control_) {
                amount = std::round(amount);
            }
            // Only individual fields and unsupported sections stop at zero.
            const auto& draft = *input_.surface_;
            const bool ball = !second && input_.surface_source_ &&
                draft.ContactBall(input_.surface_source_->surface_.get()).has_value();
            if (stopped && (amount - g.start_) * limit->bound_ >= 0) {
                amount = g.start_;
            }
            if (std::isfinite(amount)) {
                const auto raw = int(std::round(std::clamp(amount, -1.e6f, 1.e6f) * 1000));
                const int ticks = ball || draft.SignedBlendGrip() ? raw
                    : SurfaceDrag::Constrain(draft.op_.tool_, second, raw);
                if (ticks != raw) {
                    if (g.travel_) g.travel_->Rebase(ticks * .001 - g.start_);
                    g.start_ = float(ticks * .001);
                    handle_motion_.Rebase({g.press_->x, g.press_->y});
                }
                if (ticks != std::round(draft.GripValue(second) * 1000.)) {
                    if (!draft.dragging_) {
                        if (second) {
                            send(Command::SURFACE_INPUT, 2);
                        } else if (ball || (draft.SignedBlendGrip() && draft.op_.tool_ == Tool::CHAMFER)) {
                            send(Command::SURFACE_INPUT, SurfaceDraft::kContactGrip);
                        }
                    }
                    send(second ? Command::SURFACE_SECOND : Command::SURFACE_DRAG, ticks);
                }
            }
        }
        if (event.type_ == Type::UP) {
            const bool selectEnd = reverse_haft_ && g.handle_capture_ && !g.dragging_ &&
                                   !input_.surface_->symmetric_ &&
                                   input_.surface_->second_ != second;
            g.press_.reset();
            g.dragging_ = g.handle_capture_ = false;
            g.travel_.reset();
            SurfaceHandleHover(size);
            if (reverse_haft_) {
                OrientHandle();
                SurfaceHandleHover(size);
                Invalidate(false);
            }
            if (selectEnd) {
                send(Command::SURFACE_INPUT, second ? 1 : 0);
            }
            send(Command::SURFACE_END, 0);
        }
        return true;
    }
    if (event.type_ == Type::MOVE && (!input_.surface_->Active() || input_.surface_->matching_)) {
        auto hit = HitSurfacePart(cursor, size);
        if (hit != g.hover_) {
            g.hover_ = hit;
            DrawSurface();
        }
    }
    return false;
}
}
