/** @file overlay.cc
 * @brief Depth-tested native boundaries, selection tint and editable NURBS poles.
 */
#include "../dashboard/renderer.h"
#include "construction-grid.h"
#include "boolean-frame.h"
#include "components/nerion/scene/object-transform.h"
#include "app/sr3d/model/surface/bridge-handles.h"
#include "components/nerion/renderable/line-2.h"
#include "components/nerion/renderable/points.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/material/basic.h"
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>

namespace XOS::Sr3d::Detail {
void DashboardRenderer::DrawSurface() {
    using D             = SurfaceDomain;
    const auto& entry   = entries_[input_.active_];
    const auto& draft   = *input_.surface_;
    const auto& op      = draft.op_;
    const auto& hover   = surface_gesture_.hover_;
    const auto& model   = *entry.version_->surface_;
    const bool  boolean = draft.InBoolean() && draft.candidate_ && input_.surface_source_;
    const auto  retained =
        draft.candidate_ ? draft.OutputOperation().RetainedTools() : std::vector<uint32_t>{};
    if (!entry.root_->Children().empty()) {
        auto mesh = std::dynamic_pointer_cast<Nerion::Mesh>(entry.root_->Children().front());
        if (mesh && !mesh->GetGeometry()->Groups().empty()) {
            if (retained.empty()) {
                mesh->materials_.clear();
            } else {
                mesh->materials_ = {mesh->GetMaterial()};
            }
        }
    }
    if (wire_) {
        wire_->Remove();
    }
    auto group = entry.root_->CreateChild<Nerion::Group>();
    wire_      = group;
    std::array<float, 16> matrix{};
    std::copy_n(glm::value_ptr(entry.residual_), 16, matrix.begin());
    group->matrix_     = matrix;
    constexpr int gold = 6, polygon = 7, endpoint = 8, internal = 9, focus = 10, preview = 11,
                  toolBody = 12, targetBody = 13, count = 14;
    std::array<std::vector<Nerion::LineSegment>, count> lines;
    std::array<std::vector<Nerion::PointVertex>, count> dots;
    std::array<PartIds, count>                          faces;
    auto xyz     = [](glm::vec3 p) { return Nerion::Vec3{p.x, p.y, p.z}; };
    if (draft.PickingExtrusion()) {
        const auto& pointer = surface_gesture_.extrude_;
        const auto& from = draft.extrude_start_ ? draft.extrude_start_ : pointer.down_;
        const auto& to = pointer.point_;
        if (from) dots[gold].push_back({xyz(*from)});
        if (to) dots[focus].push_back({xyz(*to)});
        if (from && to && glm::distance(*from, *to) > 1.e-6)
            lines[preview].push_back({xyz(*from), xyz(*to)});
    }
    if (!draft.InCut() && draft.engaged_ && op.tool_ == SurfaceTool::SLICE &&
        input_.surface_source_) {
        const auto& part = input_.surface_source_->surface_->pieces_.at(op.piece_);
        const auto p = part.CutCenter(op.axis_, op.amount_);
        const auto u = (op.axis_ + 1) % 3, v = (op.axis_ + 2) % 3;
        const double margin = .09 * std::max(part.reach_[u], part.reach_[v]);
        glm::dvec3 a(0.), b(0.), normal(0.);
        a[u] = part.reach_[u] + margin;
        b[v] = part.reach_[v] + margin;
        normal[op.axis_] = 1.;
        const std::array corners{p - a - b, p + a - b, p + a + b, p - a + b};
        std::vector<Nerion::Vertex> vertices;
        auto& border = lines[draft.rejected_ ? gold : preview];
        for (size_t i = 0; i < corners.size(); ++i) {
            auto& vertex = vertices.emplace_back();
            vertex.position_ = xyz(corners[i]);
            vertex.normal_ = xyz(normal);
            border.push_back({xyz(corners[i]), xyz(corners[(i + 1) % 4])});
        }
        Nerion::MeshBasicMaterial tint;
        tint.color_ = draft.rejected_ ? Nerion::Color{1.f, .32f, .04f, 1.f}
                                      : Nerion::Color{.12f, .56f, 1.f, 1.f};
        tint.opacity_ = .14f;
        tint.side_ = Nerion::MaterialSide::DOUBLE;
        tint.transparent_ = true;
        tint.depth_write_override_ = false;
        tint.depth_test_ = false;
        auto patch = std::make_shared<Nerion::Geometry>(
            std::move(vertices), std::vector<uint32_t>{0, 1, 2, 0, 2, 3});
        group->CreateChild<Nerion::Mesh>(patch, Nerion::MeshMaterial(tint))->render_order_ = 1;
    }
    auto regions = model.Regions();
    for (uint32_t i = 0; draft.view_.curves_ && i < regions.size(); ++i) {
        const bool region =
            op.source_ == ExtrudeSource::PROFILE && std::ranges::find(op.ids_, i) != op.ids_.end();
        const bool over =
            (!draft.Active() || draft.SelectingRegions()) && hover.region_ && hover.id_ == i;
        if (region || over) {
            const auto& section = regions[i];
            auto&       outline = lines[region ? 5 : gold];
            size_t      first   = 0;
            for (auto end : section.ends_) {
                auto last = end - 1;
                for (; first < end; ++first) {
                    auto at = [&](size_t j) {
                        return xyz(section.plane_.Point(section.outline_[j]) - model.origin_);
                    };
                    outline.push_back({at(last), at(first)});
                    last = first;
                }
            }
            std::vector<Nerion::Vertex> vertices;
            std::vector<uint32_t>       indices;
            for (auto uv : section.outline_) {
                auto& vertex     = vertices.emplace_back();
                vertex.position_ = xyz(section.plane_.Point(uv) - model.origin_);
                vertex.normal_   = xyz(section.plane_.normal_);
            }
            for (auto t : section.triangles_) {
                indices.insert(indices.end(), {t.x, t.y, t.z});
            }
            if (!indices.empty()) {
                auto patch =
                    std::make_shared<Nerion::Geometry>(std::move(vertices), std::move(indices));
                Nerion::MeshBasicMaterial tint;
                tint.color_                 = region ? Nerion::Color{.21f, .49f, .92f, 1.f}
                                                     : Nerion::Color{1.f, .55f, .14f, 1.f};
                tint.opacity_               = region ? .58f : .28f;
                tint.side_                  = Nerion::MaterialSide::DOUBLE;
                tint.transparent_           = true;
                tint.depth_write_override_  = false;
                tint.depth_test_            = true;
                tint.polygon_offset_        = true;
                tint.polygon_offset_factor_ = -1;
                tint.polygon_offset_units_  = -2;
                group->CreateChild<Nerion::Mesh>(patch, Nerion::MeshMaterial(tint))->render_order_ =
                    1;
            }
        }
    }
    for (uint32_t i = 0; draft.view_.curves_ && i < model.curves_.size(); ++i) {
        const auto& gesture   = surface_gesture_;
        const bool  inspected = draft.curve_ && draft.curve_->id_ == i;
        const bool offset = op.tool_ == SurfaceTool::OFFSET_CURVE;
        const bool  profile   = op.source_ == ExtrudeSource::CURVE && op.ids_.front() == i;
        const bool  moving    = inspected && !gesture.pole_preview_.empty();
        const auto& stroke    = moving ? gesture.pole_preview_ : model.curves_[i];
        if (op.rebuild_ && input_.surface_source_) {
            auto found = std::ranges::find(op.ids_, i);
            if (found != op.ids_.end()) {
                auto trace = [&](const auto& path, int role) {
                    for (size_t j = 1; j < path.size(); ++j)
                        lines[role].push_back({xyz(path[j-1]), xyz(path[j])});
                };
                trace(input_.surface_source_->surface_->curves_[i], gold);
                if (draft.candidate_) {
                    trace(stroke, preview);
                    const auto* report = RebuildPreview(*draft.candidate_->surface_);
                    const size_t index = size_t(found - op.ids_.begin());
                    if (report && index < report->polygons_.size() && draft.view_.controls_) {
                        const auto& poles = report->polygons_[index];
                        trace(poles, polygon);
                        for (auto p : poles) dots[internal].push_back({xyz(p)});
                    }
                }
                continue;
            }
        }
        if (op.cut_ && input_.surface_source_) {
            const bool fresh = i >= input_.surface_source_->surface_->curves_.size();
            const bool target =
                draft.CuttingCurves() && (fresh || std::ranges::find(op.ids_, i) != op.ids_.end());
            const bool tool =
                std::ranges::find(op.cut_->tools_, Cutter{i}) != op.cut_->tools_.end();
            const bool hot  = hover.parameter_ && hover.id_ == i;
            int        role = hot ? gold : tool ? toolBody : target ? targetBody : 1;
            for (size_t k = 1; k < stroke.size(); ++k) {
                lines[role].push_back({xyz(stroke[k - 1]), xyz(stroke[k])});
            }
            if (target && draft.candidate_ && !stroke.empty()) {
                dots[preview].push_back({xyz(stroke.front())});
                dots[preview].push_back({xyz(stroke.back())});
            }
            continue;
        }
        if (inspected && draft.InsertingKnot() && stroke.size() >= 2) {
            const double u = hover.id_ == i && hover.parameter_ ? *hover.parameter_ : draft.knot_percent_ * .01;
            if (u > 0. && u < 1.) {
                const double t = u * (stroke.size() - 1);
                const auto j = std::min(size_t(t), stroke.size() - 2);
                dots[focus].push_back({xyz(glm::mix(stroke[j], stroke[j + 1], float(t - j)))});
            }
        } else if (inspected && !draft.Allows(D::POINT) && !stroke.empty()) {
            dots[focus].push_back({xyz(stroke.front())});
            if (!draft.curve_->closed_) dots[endpoint].push_back({xyz(stroke.back())});
        }
        if (inspected && draft.Allows(D::POINT)) {
            const auto& points = draft.curve_->poles_;
            auto        point  = [&](uint32_t j) {
                return xyz(
                    gesture.pole_index_ == j && gesture.pole_position_ ? *gesture.pole_position_
                                                                       : points[j]);
            };
            if (draft.curve_->closed_ && points.size() > 2) {
                lines[polygon].push_back({point(points.size() - 1), point(0)});
            }
            for (uint32_t j = 0; j < points.size(); ++j) {
                const auto p = point(j);
                if (j) {
                    lines[polygon].push_back({point(j - 1), p});
                }
                const bool hot =
                    hover.pole_index_ == j || draft.curve_point_ == j || gesture.pole_index_ == j;
                const bool end = !draft.curve_->closed_ && (j == 0 || j + 1 == points.size());
                dots[hot ? focus : end ? endpoint : internal].push_back({p});
            }
        }
        bool selected =
            op.CurveEdit() && !draft.candidate_ && std::ranges::find(op.ids_, i) != op.ids_.end();
        if (op.bridge_ && !stroke.empty()) {
            if (draft.candidate_ && i + 1 == model.curves_.size()) {
                selected = true;

            } else if (!draft.candidate_) {
                auto mark = [&](double u, int color) {
                    double t = u * (stroke.size() - 1);
                    size_t j = size_t(t);
                    dots[color].push_back({xyz(glm::mix(
                        stroke[j], stroke[std::min(j + 1, stroke.size() - 1)], float(t - j)))});
                };
                if (draft.pending_) {
                    for (size_t slot = 0; slot < op.ids_.size(); ++slot) {
                        if (op.ids_[slot] == i) {
                            mark(op.bridge_->ends_[slot].parameter_, 2);
                        }
                    }
                }
                if (hover.parameter_ && i == hover.id_) {
                    mark(*hover.parameter_, 1);
                }
            }
        }
        const bool fixedSpline =
            !op.knife_ && draft.PointStroke() && draft.candidate_ && i + 1 == model.curves_.size();
        auto& batch = lines
            [offset && draft.candidate_ && i + 1 == model.curves_.size() ? preview
             : offset && std::ranges::find(op.ids_, i) != op.ids_.end() ? gold
             : profile  ? 5
             : moving ? preview
             : inspected || std::ranges::find(draft.curve_group_, i) != draft.curve_group_.end() ||
                     (!op.CurveEdit() && !draft.pending_ && hover.parameter_ && i == hover.id_)
                 ? gold
             : fixedSpline                                      ? 5
             : (hover.parameter_ && i == hover.id_) || selected ? 2
                                                                : 1];
        for (size_t k = 1; k < stroke.size(); ++k) {
            batch.push_back({xyz(stroke[k - 1]), xyz(stroke[k])});
        }
    }
    for (uint32_t i = 0; i < model.pieces_.size(); ++i) {
        if (std::ranges::binary_search(retained, i)) {
            continue;
        }
        const auto& piece = model.pieces_[i];
        auto        style = [&](D domain, uint32_t id) {
            if (op.cut_ && input_.surface_source_) {
                if (domain == D::BODY && !draft.CuttingCurves() &&
                    (i >= input_.surface_source_->surface_->pieces_.size() ||
                     std::ranges::find(op.ids_, i) != op.ids_.end())) {
                    return targetBody;
                }
                if (domain == D::FACE &&
                    std::ranges::find(op.cut_->tools_, Cutter{id, i}) != op.cut_->tools_.end()) {
                    return toolBody;
                }
                return hover.piece_ == i && hover.domain_ == domain && hover.id_ == id ? 1 : 0;
            }
            if (draft.candidate_ || op.CurveEdit()) {
                return 0;
            }
            if (domain == D::BODY && draft.extrusion_.Combining() &&
                std::ranges::find(draft.extrusion_.targets_, i) !=
                    draft.extrusion_.targets_.end()) {
                return targetBody;
            }
            if (op.domain_ == domain && (domain == D::BODY || i == op.piece_) &&
                std::ranges::find(op.ids_, id) != op.ids_.end()) {
                if (draft.InBoolean() && domain == D::BODY) {
                    return std::find(op.ids_.begin(), op.ids_.end(), id) - op.ids_.begin() <
                                   op.targets_
                                      ? targetBody
                                      : toolBody;
                }
                return 2;
            }
            return hover.piece_ == i && hover.domain_ == domain && hover.id_ == id ? 1 : 0;
        };
        const int whole = style(D::BODY, i);
        if (draft.view_.faces_ && (!draft.candidate_ || draft.InCut()) &&
            (draft.InCut() || op.domain_ == D::FACE || hover.domain_ == D::FACE || whole)) {
            for (uint32_t j = 0; j < piece.triangle_faces_.size(); ++j) {
                int color = std::max(whole, style(D::FACE, piece.triangle_faces_[j]));
                if (color) {
                    faces[color].push_back(piece.first_ + j);
                }
            }
        }
        for (uint32_t j = 0; j < piece.edges_.size(); ++j) {
            const auto& edge  = piece.edges_[j];
            const int   color = std::max(whole, style(D::EDGE, j));
            if (!color && (!draft.wire_ || !draft.view_.overlays_)) {
                continue;
            }
            auto& batch = lines[color];
            for (size_t k = 1; k < edge.size(); ++k) {
                batch.push_back({xyz(edge[k - 1]), xyz(edge[k])});
            }
        }
        if (draft.Allows(D::POINT) ||
            (draft.filter_ == SurfaceDraft::kDefault && piece.columns_ && !draft.pending_)) {
            for (uint32_t j = 0; j < piece.points_.size(); ++j) {
                auto p = xyz(piece.points_[j]);
                dots[style(D::POINT, j)].push_back({p});
                if (piece.columns_ && draft.wire_ && draft.view_.overlays_) {
                    if (j % piece.columns_) {
                        lines[0].push_back({xyz(piece.points_[j - 1]), p});
                    }
                    if (j >= piece.columns_) {
                        lines[0].push_back({xyz(piece.points_[j - piece.columns_]), p});
                    }
                }
            }
        }
    }
    if (op.bridge_ && !draft.pending_) {
        const auto& source = *input_.surface_source_->surface_;
        if (auto handles = BridgeHandles(source, op)) {
            const int hot = surface_gesture_.bridge_handle_;
            for (int i : {0, 1}) {
                const auto& h     = (*handles)[i];
                const auto& end   = op.bridge_->ends_[i];
                const auto  point = xyz(h.point_);
                dots[hot == i ? 2 : 1].push_back({point});
                if (end.order_) {
                    auto tip = xyz(h.Tip(end));
                    lines[4].push_back({point, tip});
                    dots[hot == i + 2 ? 2 : 5].push_back({tip});
                }
                if (op.bridge_->trim_ && hot == i) {
                    const auto& original = source.curves_[op.ids_[i]];
                    for (size_t j = 1; j < original.size(); ++j) {
                        const double cut = end.parameter_ * (original.size() - 1);
                        if (end.forward_ && j > cut) {
                            lines[4].push_back(
                                {j - 1 < cut ? point : xyz(original[j - 1]), xyz(original[j])});
                        } else if (!end.forward_ && j - 1 < cut) {
                            lines[4].push_back(
                                {xyz(original[j - 1]), j > cut ? point : xyz(original[j])});
                        }
                    }
                }
            }
        }
    }
    if (draft.candidate_ && draft.comb_ && op.bridge_) {
        for (const auto& run : BridgeCombs(model, op)) {
            for (size_t j = 0; j < run.size(); ++j) {
                const auto& bar = run[j];
                if (glm::length(bar[0] - bar[1]) > 1.e-6f) {
                    lines[3].push_back({xyz(bar[0]), xyz(bar[1])});
                }
                if (j && (bar[0] != bar[1] || run[j - 1][0] != run[j - 1][1])) {
                    lines[3].push_back({xyz(run[j - 1][1]), xyz(bar[1])});
                }
            }
        }
    }
    if (boolean) {
        const auto& source = *input_.surface_source_->surface_;
        for (size_t j = 0; j < op.ids_.size(); ++j) {
            const auto& piece = source.pieces_[op.ids_[j]];
            const int   role  = j < op.targets_ ? targetBody : toolBody;
            if (draft.view_.faces_) {
                for (uint32_t k = 0; k < piece.triangle_faces_.size(); ++k) {
                    faces[role].push_back(piece.first_ + k);
                }
            }
            if (!draft.wire_) {
                continue;
            }
            auto& outline = lines[role];
            for (const auto& edge : piece.edges_) {
                for (size_t k = 1; k < edge.size(); ++k) {
                    outline.push_back({xyz(edge[k - 1]), xyz(edge[k])});
                }
            }
        }
    }
    constexpr Nerion::Color colors[] = {
        {.023f, .031f, .045f,    1},
        { .13f,  .59f,     1,    1},
        {    1,  .54f, .026f,    1},
        { .04f,  .82f,  .55f, .84f},
        { .55f,  .56f,  .60f, .56f},
        {.035f,  .18f,  .85f,  1.f},
        { .77f,  .55f,  .06f,  1.f},
        { .55f,  .56f,  .60f, .58f},
        {.023f,  .13f,  .82f,  1.f},
        {.023f,  .13f,  .82f,  1.f},
        { .13f,  .59f,   1.f,  1.f},
        { .34f,  .82f,  .12f,  1.f},
        { .87f, .065f, .055f,  1.f},
        {.035f,  .23f,  .90f,  1.f}
    };
    for (int i = 0; i < count; ++i) {
        const bool role = i == toolBody || i == targetBody;
        if (!faces[i].empty()) {
            const auto& geometry = boolean && role ? input_.surface_source_ : entry.version_;
            if (auto patch = HighlightFaces(*geometry->cage_, faces[i])) {
                Nerion::MeshBasicMaterial tint;
                tint.color_                 = colors[i];
                tint.transparent_           = true;
                tint.opacity_ = (boolean || draft.InCut()) && role ? (i == toolBody ? .24f : .16f)
                                : i == 1                           ? .24f
                                                                   : .38f;
                tint.depth_write_override_  = false;
                tint.depth_test_            = true;
                tint.polygon_offset_        = true;
                tint.polygon_offset_factor_ = -1;
                tint.polygon_offset_units_  = -2;
                group->CreateChild<Nerion::Mesh>(patch, Nerion::MeshMaterial(tint))->render_order_ =
                    1;
            }
        }
        if (!lines[i].empty()) {
            Nerion::LineMaterial stroke;
            stroke.color_ = op.bridge_ && i == 2 && draft.candidate_
                                ? Nerion::Color{.34f, .82f, .12f, 1.f}
                            : op.bridge_ && i == 1 ? Nerion::Color{.035f, .18f, .85f, 1.f}
                                                   : colors[i];
            if (i == 0 && (!draft.view_.faces_ || draft.view_.xray_)) {
                stroke.color_ = {.52f, .60f, .71f, 1.f};
            }
            if (boolean && role) {
                stroke.color_.a_ = .64f;
            }
            stroke.width_     = role                        ? (boolean ? .95f : 1.4f)
                                : i == gold || i == preview ? 1.55f
                                : i == polygon              ? .72f
                                : i == 5                    ? 1.25f
                                : i == 4                    ? .86f
                                : i == 3                    ? 1.1f
                                : i == 0                    ? .96f
                                : i == 1                    ? 2.f
                                                            : 2.65f;
            stroke.antialias_ = stroke.compact_ = stroke.transparent_ = true;
            stroke.depth_write_ = stroke.fog_ = false;
            // Keep the in-progress spline visible with its handles and live preview.
            // Accepted curves return to the normal depth-tested batch.
            stroke.depth_test_ = stroke.polygon_offset_ =
                !draft.view_.xray_ && i != 5 && i != polygon && i != preview &&
                !(draft.InCut() &&
                  (i == gold || i == toolBody || (draft.CuttingCurves() && i == targetBody)));
            stroke.polygon_offset_factor_ = -1;
            stroke.polygon_offset_units_  = -3;
            auto obj                      = group->CreateChild<Nerion::Line2>(
                std::make_shared<Nerion::Geometry>(std::move(lines[i])), stroke);
            obj->frustum_culled_ = false;
            obj->render_order_   = 3 + i;
        }
        if (!dots[i].empty()) {
            Nerion::PointsMaterial paint;
            paint.color_          = i ? colors[i] : Nerion::Color{1, 1, 1, 1};
            paint.size_           = i == internal ? 5
                                    : i == focus  ? 9
                                    : op.bridge_  ? (i == 2   ? 10
                                                     : i == 5 ? 6
                                                              : 8)
                                    : i           ? 8
                                                  : 5;
            paint.depth_test_     = false;
            paint.surface_marker_ = paint.transparent_ = true;
            paint.size_attenuation_ = paint.depth_write_ = paint.fog_ = false;
            auto obj = group->CreateChild<Nerion::Points>(
                std::make_shared<Nerion::Geometry>(std::move(dots[i])), paint);
            obj->frustum_culled_ = false;
            obj->render_order_   = 6 + i;
        }
    }
    if (draft.work_.Locked() && draft.view_.overlays_) {
        ConfigureWorkplaneGrid(
            *group->CreateChild<Nerion::Coordinate>(), draft.work_, model.origin_);
    }
    DrawBooleanAxes();
    DrawProfile();
}

void DashboardRenderer::DrawBooleanAxes() {
    if (auto last = boolean_axes_.lock()) {
        last->Remove();
    }
    if (!wire_ || !camera_ || wire_size_.isEmpty() || !input_.surface_source_ || !input_.surface_ ||
        !input_.surface_->HasOperands() || input_.surface_->pending_) {
        return;
    }
    const auto& draft = *input_.surface_;
    const auto& entry = entries_[input_.active_];
    const auto  clip =
        ClipTransform(wire_size_) * Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    auto frame = BooleanFrame::Project(
        *input_.surface_source_->surface_,
        draft.op_,
        clip,
        {wire_size_.width(), wire_size_.height()});
    if (!frame) {
        return;
    }
    auto group               = wire_->CreateChild<Nerion::Group>();
    boolean_axes_            = group;
    const auto           xyz = [](glm::vec3 p) { return Nerion::Vec3{p.x, p.y, p.z}; };
    constexpr std::array colors{
        Nerion::Color{  1.f, .088f, .086f, 1.f},
        Nerion::Color{ .32f,  .88f, .065f, 1.f},
        Nerion::Color{.064f,  .36f,   1.f, 1.f}
    };
    const auto p     = frame->center_;
    auto       point = [&](glm::vec3 center, Nerion::Color color, float size) {
        Nerion::PointsMaterial paint;
        paint.size_       = size;
        paint.color_      = color;
        paint.depth_test_ = paint.size_attenuation_ = paint.depth_write_ = paint.fog_ = false;
        paint.transparent_ = paint.surface_marker_ = true;
        std::vector<Nerion::PointVertex> vertices{{xyz(center)}};
        auto                             dot = group->CreateChild<Nerion::Points>(
            std::make_shared<Nerion::Geometry>(std::move(vertices)), paint);
        dot->frustum_culled_ = false;
        dot->render_order_   = 32;
    };
    for (int i = 0; i < 3; ++i) {
        const bool rotate = draft.motion_ && draft.motion_->kind_ == SurfaceTool::ROTATE;
        const bool active = draft.motion_
                              ? i == draft.motion_->axis_ || draft.motion_->kind_ == SurfaceTool::SCALE
                              : i == surface_gesture_.boolean_hover_;
        const auto color  = active ? Nerion::Color{1.f, .65f, .06f, 1.f} : colors[i];
        std::vector<Nerion::LineSegment> segments;
        if (rotate && active) {
            auto at = [&](int j) {
                const float angle = glm::radians(5.f * j);
                auto        v     = p;
                v[(i + 1) % 3] += frame->length_ * std::cos(angle);
                v[(i + 2) % 3] += frame->length_ * std::sin(angle);
                return xyz(v);
            };
            for (int j = 0; j < 72; ++j) {
                segments.push_back({at(j), at(j + 1)});
            }
        } else if (glm::length(frame->handles_[i]) >= 14.f) {
            auto tip = p;
            tip[i] += frame->length_;
            segments.push_back({xyz(p), xyz(tip)});
            point(tip, color, active ? 10.f : 8.f);
        }
        if (segments.empty()) {
            continue;
        }
        Nerion::LineMaterial pen;
        pen.color_     = color;
        pen.width_     = active ? 2.4f : 1.8f;
        pen.antialias_ = pen.compact_ = pen.transparent_ = true;
        pen.depth_write_ = pen.depth_test_ = pen.fog_ = false;
        auto line                                     = group->CreateChild<Nerion::Line2>(
            std::make_shared<Nerion::Geometry>(std::move(segments)), pen);
        line->frustum_culled_ = false;
        line->render_order_   = 31;
    }
    point(p, {.97f, .97f, .97f, 1.f}, 7.f);
}

/** @brief Replace only the sketch layer as the pointer moves over a large assembly. */
void DashboardRenderer::DrawProfile() {
    if (auto previous = profile_overlay_.lock()) {
        previous->Remove();
    }
    Invalidate();
    const auto& op = input_.surface_->op_;
    if ((!op.Sketch() && !op.Stroke()) || !wire_) {
        return;
    }
    const auto& source = *input_.surface_source_->surface_;
    const auto& plane  = input_.surface_->Support(source);
    const auto& g      = surface_gesture_;
    const auto& shape  = op.profile_ ? op.profile_ : g.outline_;
    auto        group  = wire_->CreateChild<Nerion::Group>();
    profile_overlay_   = group;
    auto xyz           = [&](glm::dvec2 uv) {
        const glm::vec3 p = plane.Point(uv) - source.origin_;
        return Nerion::Vec3{p.x, p.y, p.z};
    };
    std::vector<Nerion::LineSegment> lines;
    std::vector<Nerion::PointVertex> dots;
    if (input_.surface_->PointStroke()) {
        const auto fixed = op.StrokePath();
        auto       path  = fixed;
        auto       xyz   = [&](glm::dvec3 uvw) {
            const glm::vec3 p = plane.Point3(uvw) - source.origin_;
            return Nerion::Vec3{p.x, p.y, p.z};
        };
        const bool  line   = op.tool_ == SurfaceTool::LINE;
        const bool  circular = CircularTool(op.tool_);
        std::optional<CircularPath> circle;
        bool invalid = false;
        const auto& lock   = input_.surface_->stroke_;
        auto        cursor = g.StrokeCursor(lock.axis_);
        const bool  close =
            !op.knife_ && g.spline_point_ == 0 && path.size() >= 3 && cursor == path.front() && !lock.Locked();
        if (input_.surface_->KnifeComplete() && !g.spline_point_) cursor.reset();
        auto target = g.spline_point_;
        if (!target && input_.surface_->FixKnifeStart()) target = 0;
        const bool existing = !lock.Locked() && target && *target < path.size();
        // Typing immediately after a click has no intervening mouse move.
        // Use the same fallback direction as the Enter handler.
        if (!cursor && !path.empty() && ((line && !lock.values_[0].empty()) ||
            (circular && (!lock.values_[0].empty() || !lock.values_[1].empty())))) {
            cursor = path.back();
        }
        const bool retry = input_.surface_->RetryingKnife() && !existing && cursor;
        if (retry) path.pop_back();
        if (cursor && !path.empty() && !existing) {
            if (circular) {
                if (auto pick = CircularTarget(op, lock, plane, *cursor, g.arc_turn_.major_)) {
                    cursor = pick->point_;
                    circle = pick->arc_;
                } else {
                    invalid = true;
                }
            } else {
                cursor = lock.Target(plane, path.back(), *cursor);
            }
        }
        if (cursor) {
            if (close && line) {
                path.push_back(*cursor);
            } else if (existing) {
                path[*target] = *cursor;
            } else if (path.size() < 4096) {
                path.push_back(*cursor);
            }
        }
        SpatialPreview preview;
        if (circular) {
            if (!circle && !invalid && path.size() == CircularClicks(op.tool_))
                circle = SolveCircular(op.tool_, path, op.flip_arc_, op.tilt_circle_);
            if (circle) {
                int count = std::max(16, int(std::ceil(32. * std::abs(circle->sweep_))));
                for (int i = 0; i <= count; ++i)
                    preview.line_.push_back(circle->At(double(i) / count));
            } else if (path.size() == 2 && !invalid) {
                preview.line_ = path;
            }
        } else if (line) {
            if (path.size() > 1) {
                if ((!existing || close) && cursor && !retry) {
                    preview.line_ = {path[path.size() - 2], path.back()};
                } else {
                    preview.line_ = path;
                }
            }
        } else {
            preview =
                PreviewSpatialSpline(plane, path, close ? CloseSpline(op.spline_) : op.spline_);
        }
        const bool     changed    = close || path != fixed;
        const bool     committed  = input_.surface_->candidate_ && !op.knife_;
        const bool     continuing = !circular && !retry && changed && !existing && fixed.size() >= 2;
        SpatialPreview previous;
        if (continuing && !line) {
            if (committed) {
                previous.poles_ = DraftPoles(*input_.surface_->candidate_->surface_, plane);
            } else {
                previous = PreviewSpatialSpline(plane, fixed, op.spline_);
            }
        }
        const auto& polygon = continuing && !line ? previous.poles_ : preview.poles_;
        auto        stroke  = [&](const std::vector<glm::dvec3>& points,
                          Nerion::Color                  color,
                          float                          width,
                          int                            order) {
            if (points.size() < 2) {
                return;
            }
            std::vector<Nerion::LineSegment> segments;
            segments.reserve(points.size() - 1);
            for (size_t i = 1; i < points.size(); ++i) {
                segments.push_back({xyz(points[i - 1]), xyz(points[i])});
            }
            Nerion::LineMaterial pen;
            pen.color_     = color;
            pen.width_     = width;
            pen.antialias_ = pen.compact_ = pen.transparent_ = true;
            pen.depth_write_ = pen.depth_test_ = pen.fog_ = false;
            auto obj = group->CreateChild<Nerion::Line2>(
                std::make_shared<Nerion::Geometry>(std::move(segments)), pen);
            obj->frustum_culled_ = false;
            obj->render_order_   = order;
        };
        auto markers = [&](std::vector<Nerion::PointVertex> points,
                           Nerion::Color                    color,
                           float                            size,
                           int                              order) {
            if (points.empty()) {
                return;
            }
            Nerion::PointsMaterial paint;
            paint.color_      = color;
            paint.size_       = size;
            paint.depth_test_ = paint.size_attenuation_ = paint.depth_write_ = paint.fog_ = false;
            paint.transparent_ = paint.surface_marker_ = true;
            auto obj                                   = group->CreateChild<Nerion::Points>(
                std::make_shared<Nerion::Geometry>(std::move(points)), paint);
            obj->frustum_culled_ = false;
            obj->render_order_   = order;
        };
        const Nerion::Color blue{.023f, .13f, .82f, 1.f};
        const Nerion::Color cyan{.13f, .59f, 1.f, 1.f};
        const Nerion::Color teal{.06f, .88f, .66f, 1.f};
        if (g.reference_ && input_.surface_->snap_ && input_.surface_->view_.axes_) {
            const auto p = *g.reference_;
            const auto span =
                std::max(
                    {plane.size_.x, plane.size_.y, 100., cursor ? glm::distance(p, *cursor) : 0.}) *
                2.;
            for (auto axis : {glm::dvec3(span, 0, 0), glm::dvec3(0, span, 0)}) {
                stroke({p - axis, p + axis}, {.06f, .88f, .66f, .45f}, .85f, 9);
            }
            markers({{xyz(p)}}, teal, 9.f, 12);
        }
        if (circle) {
            const auto center = circle->center_;
            const auto start = circle->At(0.), end = circle->At(1.);
            const Nerion::Color guide{.48f, .59f, .77f, .7f};
            stroke({center, start}, guide, .9f, 9);
            if (!FullCircle(op.tool_)) {
                stroke({center, end}, guide, .9f, 9);
                markers({{xyz(start)}, {xyz(end)}}, cyan, 6.f, 12);
            } else if (op.tool_ == SurfaceTool::DIAMETER_CIRCLE) {
                stroke({center, circle->At(.5)}, guide, .9f, 9);
            }
            markers({{xyz(center)}}, cyan, 7.f, 12);
            markers({{xyz(center)}}, {.01f, .02f, .04f, 1.f}, 3.f, 13);
        }
        if (circular && path.size() >= 2 && !CanTiltCircle(op.tool_)) {
            if (op.tool_ == SurfaceTool::TANGENT_ARC) {
                const glm::dvec3 axis(glm::distance(path.front(), path.back()) * .45, 0, 0);
                stroke({-axis, axis}, {.06f, .88f, .66f, .7f}, .95f, 9);
            } else {
                stroke({path.front(), path[1]}, {.37f, .53f, .78f, .62f}, .85f, 9);
            }
        }
        if (!line && !circular) {
            stroke(polygon, {.55f, .56f, .60f, .5f}, .72f, 10);
        }
        if (continuing && !committed) {
            stroke(line ? fixed : previous.line_, blue, 1.35f, 10);
        }
        if (!existing && !fixed.empty() && (cursor || lock.axis_ >= 0)) {
            const auto anchor  = input_.surface_->StrokeAnchor();
            const auto d       = cursor.value_or(anchor) - anchor;
            const auto delta   = glm::length(d);
            const bool aligned = !g.object_snap_ && delta > 1.e-6 &&
                                 (std::abs(d.x) < 1.e-8 || std::abs(d.y) < 1.e-8);
            if (lock.axis_ >= 0 || aligned) {
                const auto dir    = lock.axis_ >= 0 ? plane.Axis(lock.axis_) : d / delta;
                const auto extent = std::max({plane.size_.x, plane.size_.y, delta, 100.}) * 32.;
                stroke(
                    {anchor - dir * extent, anchor + dir * extent},
                    {.85f, .035f, .86f, .72f},
                    .9f,
                    9);
                markers({{xyz(anchor)}}, {.87f, .88f, .96f, 1.f}, 11.f, 12);
            }
        }
        if (!committed || changed) {
            stroke(preview.line_, changed ? Nerion::Color{.34f, .82f, .12f, 1.f} : blue, 1.35f, 11);
        }
        if (!line && !circular && op.spline_ != SplineMode::CONTROL) {
            std::vector<Nerion::PointVertex> controls;
            for (size_t i = 1; i + 1 < polygon.size(); ++i) {
                controls.push_back({xyz(polygon[i])});
            }
            markers(std::move(controls), blue, 5, 12);
        }
        std::vector<Nerion::PointVertex> smaller;
        for (size_t i = 0; i < op.path_.size(); ++i) {
            bool control = op.spline_ == SplineMode::CONTROL && i && i + 1 < fixed.size();
            (control ? smaller : dots).push_back({xyz(path[i])});
        }
        markers(std::move(smaller), blue, 5.8f, 13);
        markers(std::move(dots), blue, 8.f, 13);
        if (input_.surface_->FixKnifeStart() && !fixed.empty()) {
            markers({{xyz(fixed.front())}}, {1.f, .31f, .06f, 1.f}, 13.f, 14);
            markers({{xyz(fixed.front())}}, {.02f, .02f, .03f, 1.f}, 7.f, 15);
        }
        if (cursor && g.object_snap_ && !lock.Locked()) {
            const auto point = plane.Local3(g.object_snap_->position_);
            // Show the true target and the normal projection separately in 2D mode.
            if (glm::distance(point, *cursor) > 1.e-7) {
                stroke({point, *cursor}, {.06f, .88f, .66f, .54f}, .85f, 12);
                markers({{xyz(point)}}, teal, 8.f, 13);
            }
            markers({{xyz(point)}}, {.004f, .005f, .008f, 1.f}, 5.f, 16);
        }
        if (cursor) {
            const bool snapped = g.snapped_ && (!lock.Locked() || (op.knife_ && lock.values_[0].empty()));
            markers(
                {{xyz(*cursor)}},
                invalid || !lock.Valid() || (path.size() > 1 && preview.line_.empty())
                    ? Nerion::Color{1.f, .14f, .1f, 1.f}
                : close                        ? Nerion::Color{.34f, .82f, .12f, 1.f}
                : snapped                      ? teal
                                               : cyan,
                close                          ? 13.f
                : snapped                      ? 12.f
                : existing                     ? 10.f
                                               : 8.f,
                14);
            markers({{xyz(*cursor)}}, blue, 5.f, 15);
        } else if (auto i = input_.surface_->spline_.selected_; i < path.size()) {
            markers({{xyz(path[i])}}, cyan, 9.f, 14);
            markers({{xyz(path[i])}}, blue, 6.f, 15);
        }
        return;
    }
    if (op.Stroke()) {
        for (auto point : op.path_) {
            dots.push_back({xyz(point)});
        }
        if (!op.path_.empty() && g.cursor_ &&
            (op.tool_ != SurfaceTool::SPIRAL || op.path_.size() < 2)) {
            lines.push_back({xyz(op.path_.back()), xyz(*g.cursor_)});
        }
    }
    if (DrawingProfile() && op.tool_ == SurfaceTool::RECTANGLE && g.anchor_ &&
        input_.surface_->rectangle_ == RectangleMode::THREE_POINT && !g.rectangle_end_) {
        if (g.cursor_) lines.push_back({xyz(*g.anchor_), xyz(*g.cursor_)});
    } else if (shape && !op.Stroke()) {
        auto ring = ProfileRing(op.tool_, *shape, op.sides_);
        for (size_t i = 0; i < ring.size(); ++i) {
            lines.push_back({xyz(ring[i]), xyz(ring[(i + 1) % ring.size()])});
        }
        auto center = xyz({shape->u_, shape->v_});
        dots.push_back({center});
        if (DrawingProfile() && op.tool_ != SurfaceTool::RECTANGLE && g.cursor_) {
            lines.push_back({center, xyz(*g.cursor_)});
        }
    }
    if (DrawingProfile()) {
        if (g.rectangle_end_) dots.push_back({xyz(*g.rectangle_end_)});
        if (g.anchor_) {
            dots.push_back({xyz(*g.anchor_)});
        }
        if (g.cursor_) {
            dots.push_back({xyz(*g.cursor_)});
        } else {
            dots.push_back({xyz({0, 0})});
        }
    }
    Nerion::Color blue{.05f, .64f, 1.f, 1.f};
    if (!lines.empty()) {
        Nerion::LineMaterial stroke;
        stroke.color_     = blue;
        stroke.width_     = 2.f;
        stroke.antialias_ = stroke.compact_ = stroke.transparent_ = true;
        stroke.depth_write_ = stroke.depth_test_ = stroke.fog_ = false;
        auto obj                                               = group->CreateChild<Nerion::Line2>(
            std::make_shared<Nerion::Geometry>(std::move(lines)), stroke);
        obj->frustum_culled_ = false;
        obj->render_order_   = 10;
    }
    if (!dots.empty()) {
        Nerion::PointsMaterial paint;
        paint.color_      = blue;
        paint.size_       = 8;
        paint.depth_test_ = paint.size_attenuation_ = paint.depth_write_ = paint.fog_ = false;
        paint.transparent_ = paint.surface_marker_ = true;
        auto obj                                   = group->CreateChild<Nerion::Points>(
            std::make_shared<Nerion::Geometry>(std::move(dots)), paint);
        obj->frustum_culled_ = false;
        obj->render_order_   = 11;
    }
}
}
