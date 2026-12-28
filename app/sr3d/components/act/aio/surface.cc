/** @file surface.cc
 * @brief Coordinate one reversible CAD command per document. Coalesce drag samples on a worker.
 */
#include "c.h"
#include "app/sr3d/event/frame-view.h"
#include "app/sr3d/model/surface/inspection-map.h"
#include "components/ui/view/x/file-picker-window.h"
#include "../../module/surface/palette.h"
#include "../../module/surface/shortcuts.h"
#include "components/nerion/scene/geometry.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>

namespace XOS::Sr3d::Detail {
namespace {
using Tool   = SurfaceTool;
using Domain = SurfaceDomain;
using Cmd    = Command;

bool AppendNumber(std::string& text, int value) {
    if (!value) {
        if (!text.empty()) {
            text.pop_back();
        }
    } else if (value == '-') {
        if (text.starts_with('-')) {
            text.erase(0, 1);
        } else {
            text.insert(0, "-");
        }
    } else if (
        text.size() < 13 &&
        ((value >= '0' && value <= '9') || (value == '.' && text.find('.') == text.npos))) {
        text += char(value);
    } else {
        return false;
    }
    return true;
}

bool ViewOption(Cmd command) {
    switch (command) {
    case Cmd::SURFACE_XRAY:
    case Cmd::SURFACE_SIDEBAR:
    case Cmd::SURFACE_OVERLAYS:
    case Cmd::SURFACE_MATCAP:
    case Cmd::SURFACE_LENS_RESET:
    case Cmd::SURFACE_FOLD:
    case Cmd::SURFACE_PAGE:
    case Cmd::SURFACE_COLLAPSE:
    case Cmd::SURFACE_CLEAR:
    case Cmd::SURFACE_SNAP:
    case Cmd::SURFACE_PLANAR:
    case Cmd::SURFACE_VISIBILITY:
    case Cmd::SURFACE_SNAP_KIND:
    case Cmd::SURFACE_GRID_STEP:
    case Cmd::SURFACE_GRID:
    case Cmd::SURFACE_WIRE:       return true;
    default:                      return false;
    }
}

bool TransformOperand(SurfaceDraft& draft, const SurfaceVersion& original, Cmd command, int value) {
    if (!draft.HasOperands() || draft.pending_ ||
        (draft.accept_ && command != Cmd::SURFACE_CANCEL)) {
        return false;
    }
    if (command == Cmd::SURFACE_BOOL_MOTION && value >= int(Tool::MOVE) &&
        value <= int(Tool::SCALE)) {
        draft.BeginMotion(Tool(value), Tool(value) == Tool::ROTATE ? 2 : 0, original);
    } else if (
        (command == Cmd::SURFACE_AXIS || command == Cmd::SURFACE_BOOL_GRAB) && value >= 0 &&
        value <= 2) {
        if (!draft.motion_) {
            draft.BeginMotion(Tool::MOVE, value, original);
        } else if (draft.motion_->axis_ != value && draft.motion_->kind_ != Tool::SCALE) {
            draft.motion_->axis_ = value;
            if (!draft.motion_->Identity()) {
                draft.MotionAmount(draft.motion_->value_);
            }
        }
        // Keep the canvas input mounted until release. Replacing it on pointer
        // down discards capture before the first delta reaches the handle.
        draft.dragging_ = command == Cmd::SURFACE_BOOL_GRAB;
    } else if (!draft.motion_) {
        return false;
    } else if (command == Cmd::SURFACE_TYPE) {
        if (!AppendNumber(draft.digits_, value)) {
            return false;
        }
        const bool empty = draft.digits_.empty() && draft.motion_->kind_ == Tool::SCALE;
        draft.MotionAmount(empty ? 1. : std::strtod(draft.digits_.c_str(), nullptr));
    } else if (command == Cmd::SURFACE_DRAG || command == Cmd::SURFACE_AMOUNT) {
        draft.dragging_ = command == Cmd::SURFACE_DRAG;
        draft.digits_.clear();
        draft.MotionAmount(value * .001);
    } else if (command == Cmd::SURFACE_END) {
        draft.dragging_ = false;
    } else if (command == Cmd::SURFACE_CANCEL) {
        draft.EndMotion(false);
    } else if (command == Cmd::SURFACE_ACCEPT) {
        draft.dragging_ = false;
        if (draft.running_) {
            draft.accept_ = true;
        } else if (draft.moved_) {
            draft.EndMotion(true);
        }
    } else {
        return false;
    }
    return true;
}

void ResetPreview(SurfaceDraft& draft) {
    draft.contact_input_.reset();
    draft.setback_start_.reset();
    draft.drag_limit_.reset();
    draft.running_ = draft.rejected_ = draft.accept_ = draft.dragging_ = false;
    draft.engaged_ = draft.second_ = draft.typing_ = draft.matching_ = false;
    draft.candidate_.reset();
    draft.digits_.clear();
    draft.op_.amount_ = 0;
    if (draft.op_.TwoSided()) {
        draft.extrude_pick_ = ExtrudePick::NONE;
        draft.extrude_start_.reset();
        draft.extrude_pivot_.reset();
        draft.op_.extrude_axis_.reset();
        draft.op_.extrude_draft_ = 0.;
        draft.op_.extrude_wall_ = 0.;
        draft.extrusion_               = {};
        draft.picking_extrude_targets_ = false;
        draft.op_.secondary_           = 0;
        draft.symmetric_               = false;
        draft.unlinked_distance_       = 0.;
    }
}

void UpdateChain(SurfaceDraft& draft, const SurfaceModel& model) {
    auto& op = draft.op_;
    if (op.domain_ != Domain::EDGE || draft.seeds_.empty()) {
        return;
    }
    op.ids_ = draft.seeds_;
    if (draft.tangent_ && IsBlend(op.tool_)) {
        auto expanded = TangentEdges(model, op);
        if (!expanded.empty()) {
            op.ids_ = std::move(expanded);
        }
    }
}
}

void AioController::PickSurface(const SurfacePick& hit, bool canvas) {
    auto  state = model_.Get();
    auto& draft = state.surface_;
    if (!state.SurfaceEditing() || !state.CanEdit() || state.project_busy_) {
        return;
    }
    auto&       op    = draft.op_;
    const auto& model = *state.objects_[state.active_].version_->surface_;
    if (draft.accept_ || (hit.domain_ != Domain::AUTO && draft.Hidden(hit.piece_) && !hit.point_ &&
                          !hit.parameter_ && !hit.region_)) {
        return;
    }
    if (draft.PickingExtrusion()) {
        if (!hit.extrude_point_) return;
        if (hit.extrude_from_ && (draft.extrude_pick_ != ExtrudePick::FREE || draft.extrude_start_ ||
                                  !draft.PickExtrusion(model, *hit.extrude_from_))) return;
        if (!draft.PickExtrusion(model, *hit.extrude_point_)) return;
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.InsertingKnot()) {
        if (hit.parameter_ && hit.id_ == draft.curve_->id_ &&
            draft.ChangeCurve(Tool::INSERT_U, 100. * *hit.parameter_)) {
            model_.Restore(std::move(state));
            EvaluateSurface();
            view_->Update(model_.Get());
        }
        return;
    }
    if (draft.InCut()) {
        if (!draft.PickCut(
                model, hit.domain_, hit.piece_, hit.id_, hit.parameter_.has_value(), hit.toggle_)) {
            return;
        }
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.picking_extrude_targets_) {
        if (hit.domain_ != Domain::BODY || hit.piece_ >= model.pieces_.size() ||
            model.pieces_[hit.piece_].kind_ != SurfaceKind::SOLID) {
            return;
        }
        draft.PickExtrudeTarget(hit.piece_, hit.toggle_);
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.InBoolean()) {
        if (draft.motion_ || hit.domain_ != Domain::BODY || hit.piece_ >= model.pieces_.size() ||
            model.pieces_[hit.piece_].kind_ != SurfaceKind::SOLID) {
            return;
        }
        draft.PickBoolean(hit.piece_, hit.toggle_);
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.pending_ == Tool::TANGENT_ARC) {
        if (!hit.parameter_ || !draft.BeginTangent(model, hit.id_, *hit.parameter_)) return;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (draft.PointStroke() && hit.point_) {
        auto index = hit.stroke_index_;
        if (draft.KnifeComplete() && !index) return;
        if (CircularTool(op.tool_)) {
            if ((op.tool_ == Tool::TANGENT_ARC && hit.stroke_index_) ||
                op.path_.size() >= CircularClicks(op.tool_)) return;
            if (!draft.spline_.Set(op, hit.stroke_index_.value_or(op.path_.size()),
                                   {*hit.point_, hit.height_}, hit.object_snap_)) return;
            if (hit.flip_arc_) op.flip_arc_ = *hit.flip_arc_;
            draft.RefreshStroke(&model);
            draft.accept_ = draft.running_;
        } else if (hit.close_stroke_ && !op.knife_ && op.path_.size() >= 3) {
            if (op.tool_ == Tool::LINE) {
                const auto first = op.StrokePoint(0);
                if (!draft.spline_.Set(op, op.path_.size(), first)) {
                    return;
                }
            } else {
                op.spline_ = CloseSpline(op.spline_);
            }
            draft.RefreshStroke(&model);
            draft.accept_ = true;
        } else if (draft.spline_.Set(
                       op,
                       index.value_or(draft.NextStrokeIndex()),
                       {*hit.point_, hit.height_},
                       hit.object_snap_)) {
            draft.RefreshStroke(&model);
        }
        draft.stroke_ = {};
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (op.Stroke() && hit.point_ && op.path_.size() < 4096) {
        if (op.tool_ == Tool::SPIRAL && op.path_.size() == 2) {
            op.path_.pop_back();
        }
        if (op.path_.empty() || glm::distance(op.path_.back(), *hit.point_) > .00001) {
            op.path_.push_back(*hit.point_);
        }
        draft.running_  = op.path_.size() >= 2;
        draft.rejected_ = false;
        draft.candidate_.reset();
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.pending_ == Tool::OFFSET_CURVE) {
        if (!hit.parameter_ || hit.id_ >= model.curves_.size()) return;
        draft.SelectCurve(model, hit.id_, false);
        draft.BeginOffset(model);
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (draft.pending_ && SurfaceOperation{*draft.pending_}.CurveEdit()) {
        if (!hit.parameter_ || hit.id_ >= model.curves_.size()) {
            return;
        }
        op.domain_ = Domain::EDGE;
        op.tool_   = *draft.pending_;
        if (op.tool_ == Tool::BRIDGE) {
            if (!draft.PickBridge(hit.id_, *hit.parameter_)) {
                return;
            }
        } else {
            op.amount_ = *hit.parameter_;
            op.ids_.push_back(hit.id_);
            draft.pending_.reset();
            draft.running_ = draft.engaged_ = true;
        }
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (!draft.pending_ && !draft.Active() && !draft.matching_ && hit.pole_index_) {
        if (!draft.curve_ || draft.curve_->id_ != hit.id_ || !draft.Allows(Domain::POINT) ||
            *hit.pole_index_ >= draft.curve_->poles_.size()) {
            return;
        }
        draft.curve_point_ = hit.pole_index_;
        draft.rejected_    = false;
        if (hit.pole_position_) {
            draft.curve_change_ = SurfaceOperation{
                Tool::MOVE_POLE, Domain::POINT, 0, {hit.id_, *hit.pole_index_}
            };
            draft.curve_change_->pole_ = hit.pole_position_;
            draft.running_ = draft.accept_ = true;
        }
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    const bool extruding = draft.pending_ == Tool::EXTRUDE;
    if ((!draft.pending_ || extruding) && !draft.matching_ &&
        (!draft.Active() || (hit.toggle_ && draft.SelectingRegions())) &&
        ((hit.region_ && draft.Allows(Domain::FACE)) || (extruding && hit.parameter_))) {
        if (hit.region_) {
            if (!draft.PickRegion(model, hit.id_, hit.point_, hit.toggle_)) {
                return;
            }
        } else {
            if (hit.id_ >= model.sections_.size()) {
                return;
            }
            draft.Clear();
            op.tool_       = Tool::EXTRUDE;
            op.source_     = ExtrudeSource::CURVE;
            op.ids_        = {hit.id_};
            draft.engaged_ = true;
        }
        model_.Restore(std::move(state));
        view_->Update(model_.Get(), canvas && extruding);
        return;
    }
    if (extruding) {
        if (hit.domain_ != Domain::FACE && hit.domain_ != Domain::EDGE) {
            return;
        }
        draft.pending_.reset();
    }
    if (!draft.pending_ && !draft.Active() && !draft.matching_ && hit.parameter_ &&
        draft.Allows(Domain::EDGE)) {
        draft.SelectCurve(model, hit.id_, hit.toggle_);
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (hit.profile_ && draft.Drawing() && hit.domain_ == op.domain_ && hit.piece_ == op.piece_ &&
        (op.plane_ || hit.id_ == op.ids_.front())) {
        draft.FinishOutline(*hit.profile_);
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.matching_) {
        if (hit.domain_ != Domain::FACE || hit.piece_ >= model.pieces_.size()) {
            return;
        }
        const auto& planes = model.pieces_[hit.piece_].planes_;
        if (hit.id_ >= planes.size() || !planes[hit.id_]) {
            return;
        }
        const auto& target = *planes[hit.id_];
        const auto& source = *model.pieces_[op.piece_].planes_[op.ids_.front()];
        if (std::abs(glm::dot(source.normal_, target.normal_)) < .999999) {
            return;
        }
        double depth = glm::dot(target.origin_ - source.origin_, source.normal_);
        if (std::abs(depth) > 1e6 || std::abs(depth) < .0005) {
            return;
        }
        draft.matching_ = false;
        model_.Restore(std::move(state));
        SurfaceAction(Cmd::SURFACE_AMOUNT, int(std::round(depth * 1000)));
        return;
    }
    auto       draw  = draft.pending_;
    const bool knife = op.knife_;
    const bool flip = op.flip_arc_, tilt = op.tilt_circle_;
    if (draw && *draw < Tool::RECTANGLE) {
        if (hit.domain_ != Domain::BODY || hit.piece_ >= model.pieces_.size() ||
            model.pieces_[hit.piece_].kind_ != SurfaceKind::SOLID) {
            return;
        }
        if (!draft.Selected()) {
            op.domain_ = Domain::BODY;
            op.piece_  = hit.piece_;
            op.ids_    = {hit.piece_};
            op.tool_   = Tool::MOVE;
        } else {
            return;
        }
        draft.pending_.reset();
        model_.Restore(std::move(state));
        SurfaceAction(Cmd::SURFACE_TOOL, int(*draw));
        return;
    }
    if (draw && knife && hit.domain_ != Domain::FACE) {
        return;
    }
    if (draw && hit.domain_ == Domain::AUTO) {
        // A first click in empty space starts on the local XY plane. A side-on
        // view would be singular, so choose its facing principal plane instead.
        auto source = PlaneSource::XY;
        if (auto camera = view_->CameraPlane()) {
            auto n = glm::abs(camera->Normal());
            if (n.z < .15) {
                source = n.x > n.y ? PlaneSource::YZ : PlaneSource::XZ;
            }
        }
        draft.work_ = {source, PrincipalPlane(source, model.origin_)};
        draft.BeginDrawing(*draw, *state.objects_[state.active_].version_);
        op.flip_arc_ = flip;
        op.tilt_circle_ = tilt;
        model_.Restore(std::move(state));
        view_->Update(model_.Get(), canvas);
        return;
    }
    if (draw) {
        if (hit.domain_ != Domain::FACE || hit.piece_ >= model.pieces_.size()) {
            return;
        }
        const auto& piece = model.pieces_[hit.piece_];
        if (piece.kind_ != SurfaceKind::SOLID || hit.id_ >= piece.planes_.size() ||
            !piece.planes_[hit.id_]) {
            return;
        }
    }
    if (draft.Active()) {
        return;
    }
    if (hit.domain_ == Domain::AUTO) {
        if (hit.toggle_) {
            return;
        }
        draft.Clear();
    } else {
        if (hit.piece_ >= model.pieces_.size()) {
            return;
        }
        const auto& piece = model.pieces_[hit.piece_];
        const auto  limit = hit.domain_ == Domain::POINT  ? piece.points_.size()
                            : hit.domain_ == Domain::EDGE ? piece.edges_.size()
                            : hit.domain_ == Domain::FACE ? piece.faces_
                                                          : model.pieces_.size();
        if (hit.id_ >= limit || (hit.domain_ == Domain::EDGE && !piece.PickableEdge(hit.id_))) {
            return;
        }
        if (draw || draft.curve_ || !draft.curve_group_.empty() || !hit.toggle_ || hit.domain_ != op.domain_ ||
            (hit.domain_ != Domain::BODY && hit.piece_ != op.piece_)) {
            draft.Clear();
            op.domain_ = hit.domain_;
            op.piece_  = hit.piece_;
        }
        if (!draft.seeds_.empty()) {
            op.ids_ = draft.seeds_;
        }
        auto it = std::ranges::find(op.ids_, hit.id_);
        if (it != op.ids_.end()) {
            op.ids_.erase(it);
        } else {
            op.ids_.push_back(hit.id_);
        }
        if (op.ids_.empty()) {
            draft.Clear();
        } else {
            if (op.domain_ == Domain::BODY) {
                op.piece_ = op.ids_.front();
            }
            auto tools = SurfaceTools(model, op);
            if (tools.empty()) {
                draft.Clear();
            } else {
                op.tool_ = draw.value_or(op.domain_ == Domain::BODY ? Tool::MOVE : tools.front());
                if (extruding) {
                    if (std::ranges::find(tools, Tool::EXTRUDE) == tools.end()) return;
                    op.tool_ = Tool::EXTRUDE;
                    draft.StartFaceExtrusion(model);
                }
                draft.engaged_ = op.domain_ != Domain::BODY || draft.Immediate();
                draft.BeginStroke();
                op.knife_ = knife && draft.PointStroke() && !CircularTool(op.tool_);
                op.flip_arc_ = flip && CanFlipArc(op.tool_);
                op.tilt_circle_ = tilt && CanTiltCircle(op.tool_);
                draft.typing_ = draft.second_ = draft.collapsed_ = false;
                if (op.domain_ == Domain::EDGE) {
                    draft.seeds_ = op.ids_;
                    UpdateChain(draft, model);
                }
                op.secondary_ = 0.;
                if (draft.Immediate()) {
                    op.amount_ = 1.;
                }
            }
        }
    }
    draft.running_ = draft.Active() && !draft.Drawing() && op.HasExtent();
    // Preserve the pointer owner through the first drag on a new face or edge.
    if (draft.Selected()) {
        draft.page_ = op.piece_ / SurfaceDraft::kPageSize;
    }
    const bool direct = canvas && !hit.toggle_ && draft.engaged_ && !draft.Immediate();
    model_.Restore(std::move(state));
    EvaluateSurface();
    view_->Update(model_.Get(), direct);
}

void AioController::SurfaceAction(Command command, int value) {
    auto state = model_.Get();
    if (!state.SurfaceEditing() || !state.CanEdit() || state.project_busy_) {
        return;
    }
    auto&       draft = state.surface_;
    auto&       op    = draft.op_;
    auto&       item  = state.objects_[state.active_];
    const auto& model = *item.version_->surface_;
    if (draft.curve_change_ && command != Cmd::SURFACE_CANCEL && command != Cmd::SURFACE_CLEAR) {
        return;
    }
    if (command == Cmd::SURFACE_EXTRUDE_PICK) {
        if (!draft.BeginExtrudePick(ExtrudePick(value))) return;
        draft.extrusion_.Resolve(model, op);
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.PickingExtrusion() && !ViewOption(command)) {
        if (command == Cmd::SURFACE_ACCEPT) return;
        draft.BeginExtrudePick(ExtrudePick::NONE);
    }
    if (draft.InBoolean() &&
        (command == Cmd::SURFACE_BOOL_MOTION || command == Cmd::SURFACE_AXIS ||
         command == Cmd::SURFACE_BOOL_GRAB || (draft.motion_ && !ViewOption(command)))) {
        if (TransformOperand(draft, item.version_, command, value)) {
            model_.Restore(std::move(state));
            EvaluateSurface();
            view_->Update(model_.Get(), model_.Get().surface_.dragging_);
        }
        return;
    }
    const bool startCut = (command == Cmd::SURFACE_BEGIN || command == Cmd::SURFACE_TOOL) &&
                          value == int(Tool::SLICE);
    if (startCut || (command >= Cmd::SURFACE_CUT_ROLE && command <= Cmd::SURFACE_CUT_REMOVE)) {
        if (draft.accept_ || draft.dragging_) {
            return;
        }
        if (startCut || command == Cmd::SURFACE_CUT_KIND) {
            if ((draft.Active() && !draft.InCut()) || draft.InBoolean()) {
                return;
            }
            state.tool_       = ViewportTool::SELECT;
            const bool curves = !startCut && value != 0;
            if (!draft.InCut() || curves != draft.CuttingCurves()) {
                draft.BeginCut(model, curves);
            }
        } else {
            if (!draft.InCut()) {
                return;
            }
            if (command == Cmd::SURFACE_CUT_ROLE) {
                draft.picking_tools_ = value != 0;
            } else if (command == Cmd::SURFACE_CUT_REMOVE) {
                draft.RemoveCutPick();
            } else {
                auto& cut = *op.cut_;
                if (command == Cmd::SURFACE_CUT_EXTEND) {
                    cut.extend_ = !cut.extend_;
                } else if (cut.direction_) {
                    cut.direction_.reset();
                } else {
                    auto camera = view_->CameraPlane();
                    if (!camera || !camera->Valid()) {
                        return;
                    }
                    cut.direction_ = glm::normalize(camera->Normal());
                }
                draft.RefreshCut();
            }
        }
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (draft.InCut()) {
        if (command == Cmd::SURFACE_AXIS && !draft.accept_ && value >= 0 && value < 3 &&
            draft.CanCutByAxis(model)) {
            op.cut_.reset();
            draft.before_cut_.reset();
            draft.picking_tools_ = false;
        } else if (
            command != Cmd::SURFACE_ACCEPT && command != Cmd::SURFACE_CANCEL &&
            !ViewOption(command)) {
            return;
        }
    }
    auto tools = SurfaceTools(model, op, draft.seeds_.size());
    if (command == Cmd::SURFACE_HIDE || command == Cmd::SURFACE_ISOLATE ||
        command == Cmd::SURFACE_SHOW_PIECE) {
        if (!ChangeVisibility(draft, model.pieces_.size(), command, value)) {
            return;
        }
        draft.more_ = false;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_SIDEBAR || command == Cmd::SURFACE_XRAY ||
        command == Cmd::SURFACE_OVERLAYS) {
        auto& options = draft.view_;
        auto& visible = command == Cmd::SURFACE_XRAY       ? options.xray_
                        : command == Cmd::SURFACE_OVERLAYS ? options.overlays_
                        : value                            ? options.inspector_
                                                           : options.rail_;
        visible       = !visible;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_REPEAT) {
        if (!draft.repeat_ || !draft.ShortcutNumbers() || draft.InBoolean()) {
            return;
        }
        const auto entry = ToolChoice(*draft.repeat_);
        if (entry.command_ == Cmd::SURFACE_TOOL &&
            std::ranges::find(tools, *draft.repeat_) == tools.end() &&
            *draft.repeat_ != Tool::EXTRUDE && *draft.repeat_ != Tool::OFFSET_CURVE &&
            *draft.repeat_ != Tool::REBUILD_CURVE) {
            return;
        }
        SurfaceAction(entry.command_, entry.value_);
        return;
    }
    if (command == Cmd::SURFACE_CHOOSE) {
        if (!draft.finder_ && !draft.more_) {
            return;
        }
        auto matches = SurfaceChoices(model, draft);
        if (value < 0 || size_t(value) >= matches.size() || !matches[value].enabled_) {
            return;
        }
        const auto entry = matches[value];
        draft.finder_ = draft.more_ = false;
        draft.query_.clear();
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        view_->Publisher()(entry.command_, entry.value_);
        return;
    }
    if (command == Cmd::SURFACE_CONVERT || command == Cmd::SURFACE_ALL ||
        command == Cmd::SURFACE_INVERT || command == Cmd::SURFACE_ADJACENT) {
        if (draft.Active() || draft.pending_ || draft.matching_ || draft.accept_ ||
            model.pieces_.empty()) {
            return;
        }
        const auto piece = op.piece_;
        if (piece >= model.pieces_.size()) {
            return;
        }
        auto                  target = Domain::BODY;
        std::vector<uint32_t> ids;
        if (command != Cmd::SURFACE_CONVERT) {
            if (command != Cmd::SURFACE_ALL) {
                if (!draft.Selected() || op.plane_ || op.TwoSided() || op.CurveEdit() ||
                    (command == Cmd::SURFACE_ADJACENT && op.domain_ != Domain::FACE)) {
                    return;
                }
                target = op.domain_;
            }
            ids = SurfaceSelectionIds(model, draft, command, value);
        } else {
            if (value < 1 || value > int(Domain::BODY)) {
                return;
            }
            target = Domain(value);
            if (draft.curve_ && (target == Domain::POINT || target == Domain::EDGE)) {
                draft.ApplyFilter(value, false);
                model_.Restore(std::move(state));
                view_->Update(model_.Get());
                return;
            }
            // SurfaceOperation addresses subentities within one native piece.
            if (op.domain_ == Domain::BODY && op.ids_.size() > 1) {
                return;
            }
            ids = ConvertSurfaceSelection(model, op, target);
        }
        draft.Clear();
        state.tool_ = ViewportTool::SELECT;
        if (!ids.empty()) {
            op.domain_           = target;
            op.piece_            = target == Domain::BODY ? ids.front() : piece;
            op.ids_              = std::move(ids);
            const auto available = SurfaceTools(model, op);
            if (target != Domain::BODY && !available.empty()) {
                op.tool_       = available.front();
                draft.engaged_ = true;
                if (target == Domain::EDGE) {
                    draft.seeds_ = op.ids_;
                    UpdateChain(draft, model);
                }
            } else {
                // Selection itself must never start a boolean operation.
                op.tool_ = Tool::MOVE;
            }
            draft.page_ = op.piece_ / SurfaceDraft::kPageSize;
        }
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_RECTANGLE) {
        if (value < 0 || value > int(RectangleMode::THREE_POINT) || draft.accept_) return;
        const bool switching = draft.pending_ == Tool::RECTANGLE ||
                               (op.tool_ == Tool::RECTANGLE && draft.Drawing());
        if (!switching && draft.Active()) return;
        draft.rectangle_ = RectangleMode(value);
        if (switching) {
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
            return;
        }
        command = Cmd::SURFACE_DRAW;
        value = int(Tool::RECTANGLE);
    }
    if (command == Cmd::SURFACE_CURVE_DRAW && !draft.Active() &&
        (value == int(SplineMode::THROUGH) || value == int(SplineMode::CONTROL))) {
        draft.spline_mode_ = SplineMode(value);
        command            = Cmd::SURFACE_DRAW;
        value              = int(Tool::SPLINE);
    }
    if (command == Cmd::SURFACE_PLANE || command == Cmd::SURFACE_PLANE_OFFSET) {
        if (draft.accept_ || draft.pending_ == Tool::TANGENT_ARC ||
            (draft.Active() && (!draft.Drawing() || !op.path_.empty()))) {
            return;
        }
        if (command == Cmd::SURFACE_PLANE_OFFSET) {
            if (!draft.work_.Locked() || std::abs(value * .001) > 1e6) {
                return;
            }
            draft.work_.offset_ = value * .001;
        } else {
            if (value < 0 || value > int(PlaneSource::CAMERA)) {
                return;
            }
            auto                      source = PlaneSource(value);
            std::optional<PlaneFrame> frame;
            if (source == PlaneSource::SELECTION) {
                frame = SelectionPlane(model, op);
            } else if (source == PlaneSource::CAMERA) {
                frame = view_->CameraPlane();
            } else {
                frame = PrincipalPlane(source, model.origin_);
            }
            if (!frame || !frame->Valid()) {
                return;
            }
            draft.work_ = {source, *frame};
        }
        auto draw = draft.Drawing() ? std::optional{op.tool_} : draft.pending_;
        if (draw && (SurfaceOperation{*draw}.Sketch() || SurfaceOperation{*draw}.Stroke())) {
            if (draft.work_.Locked()) {
                draft.BeginDrawing(*draw, *item.version_);
            } else {
                draft.Clear();
                draft.pending_ = *draw;
            }
        }
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (draft.InsertingKnot()) {
        if (command == Cmd::SURFACE_CANCEL) {
            draft.pending_.reset();
            draft.rejected_ = false;
            draft.curve_change_.reset();
            draft.accept_ = draft.running_ = false;
        } else if (command == Cmd::SURFACE_AMOUNT) {
            draft.knot_percent_ = value * .001;
            draft.rejected_ = value <= 0 || value >= 100000;
        } else if (command == Cmd::SURFACE_ACCEPT) {
            if (draft.rejected_ || !draft.ChangeCurve(Tool::INSERT_U, draft.knot_percent_)) return;
        } else if (command == Cmd::SURFACE_CLEAR) {
            draft.Clear();
        } else {
            return;
        }
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_TOOL && value == int(Tool::REBUILD_CURVE)) {
        if (!draft.BeginRebuild()) return;
        state.tool_ = ViewportTool::SELECT;
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (command >= Cmd::SURFACE_REBUILD_MODE && command <= Cmd::SURFACE_REBUILD_WEIGHT) {
        if (!draft.UpdateRebuild(command, value)) return;
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get(), model_.Get().surface_.dragging_);
        return;
    }
    if (command == Cmd::SURFACE_TOOL && value == int(Tool::OFFSET_CURVE)) {
        if (!draft.BeginOffset(model)) return;
        state.tool_ = ViewportTool::SELECT;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_TOOL && (value == int(Tool::JOIN_CURVES) || value == int(Tool::UNJOIN_CURVE))) {
        if (!draft.ChangeChain(Tool(value))) return;
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_TOOL && draft.curve_ && !draft.pending_ && !draft.Active() &&
        (value == int(Tool::REVERSE) || value == int(Tool::DEGREE_U) || value == int(Tool::INSERT_U))) {
        if (value == int(Tool::INSERT_U)) {
            if (!draft.curve_->clamped_) return;
            draft.pending_ = Tool::INSERT_U;
            draft.knot_percent_ = 50.;
            draft.rejected_ = false;
            state.tool_ = ViewportTool::SELECT;
        } else if (!draft.ChangeCurve(Tool(value))) return;
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_TOOL && value == int(Tool::EXTRUDE) && !draft.Selected() &&
        !draft.Active()) {
        if (draft.curve_) {
            const auto id = draft.curve_->id_;
            draft.Clear();
            op.tool_   = Tool::EXTRUDE;
            op.source_ = ExtrudeSource::CURVE;
            op.ids_    = {id};
            tools      = SurfaceTools(model, op);
        } else {
            command = Cmd::SURFACE_BEGIN;
        }
    }
    if (command == Cmd::SURFACE_TOOL && value >= int(Tool::BRIDGE) &&
        value <= int(Tool::SPLIT_CURVE)) {
        command = Cmd::SURFACE_BEGIN;
    }
    if (op.SolidExtrude() && draft.engaged_ &&
        (command == Cmd::SURFACE_MODE || command == Cmd::SURFACE_INDIVIDUAL || command == Cmd::SURFACE_KEEP ||
         command == Cmd::SURFACE_BOOL_ROLE)) {
        if (draft.accept_) {
            return;
        }
        auto& options = draft.extrusion_;
        if (command == Cmd::SURFACE_INDIVIDUAL) {
            if (!op.FaceExtrude() || op.ids_.size() < 2 || draft.dragging_) return;
            options.individual_ = !options.individual_;
            draft.drag_limit_.reset();
        } else if (command == Cmd::SURFACE_MODE && value == RegionExtrusion::kAutomatic) {
            if (!op.FaceExtrude() || op.ids_.size() != 1) return;
            options.automatic_ = true;
            options.targets_ = {op.piece_};
            options.Resolve(model, op);
            draft.picking_extrude_targets_ = false;
        } else if (command == Cmd::SURFACE_MODE) {
            if (value < 0 || value > int(ExtrudeMode::SLICE)) {
                return;
            }
            options.automatic_             = false;
            options.mode_                  = ExtrudeMode(value);
            draft.picking_extrude_targets_ = false;
            if (options.Combining()) {
                auto visible = draft.ExtrudeTargets(model);
                if (visible.empty()) {
                    return;
                }
                if (options.targets_.empty() && visible.size() == 1) {
                    options.targets_ = std::move(visible);
                }
                draft.picking_extrude_targets_ = options.targets_.empty();
            }
        } else if (command == Cmd::SURFACE_KEEP) {
            if (!options.Combining()) {
                return;
            }
            options.keep_ = !options.keep_;
        } else {
            if (!options.Combining()) {
                return;
            }
            if (draft.picking_extrude_targets_ && options.targets_.empty()) {
                return;
            }
            draft.picking_extrude_targets_ = !draft.picking_extrude_targets_;
        }
        draft.drag_limit_.reset();
        draft.RefreshExtrusion();
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_BOOL_ROLE || command == Cmd::SURFACE_BOOL_MODE ||
        (command == Cmd::SURFACE_SWAP && draft.InBoolean()) ||
        (command == Cmd::SURFACE_BEGIN && value == int(Tool::UNION)) ||
        (command == Cmd::SURFACE_TOOL && value >= int(Tool::UNION) &&
         value <= int(Tool::INTERSECT)) ||
        (command == Cmd::SURFACE_KEEP && draft.InBoolean())) {
        if (draft.accept_) {
            return;
        }
        if (command == Cmd::SURFACE_BEGIN) {
            if (draft.Active()) {
                return;
            }
            state.tool_ = ViewportTool::SELECT;
            draft.BeginBoolean(model);
        } else if (command == Cmd::SURFACE_TOOL && !draft.InBoolean()) {
            if (draft.Active() || std::ranges::find(tools, Tool(value)) == tools.end()) {
                return;
            }
            draft.BeginBoolean(model, Tool(value));
        } else if (!draft.InBoolean()) {
            return;
        } else if (command == Cmd::SURFACE_SWAP) {
            draft.SwapBoolean();
        } else if (command == Cmd::SURFACE_BOOL_ROLE) {
            bool same            = draft.pending_ && draft.picking_tools_ == bool(value);
            draft.picking_tools_ = value != 0;
            draft.RefreshBoolean(!same);
        } else {
            if (command == Cmd::SURFACE_KEEP) {
                op.keep_ = !op.keep_;
            } else {
                if (command == Cmd::SURFACE_TOOL) {
                    value -= int(Tool::UNION);
                }
                if (value < 0 || value > 3) {
                    return;
                }
                op.slice_ = value == 3;
                op.tool_  = op.slice_ ? Tool::CUT : Tool(int(Tool::UNION) + value);
            }
            draft.RefreshBoolean(draft.pending_.has_value());
        }
        model_.Restore(std::move(state));
        EvaluateSurface();
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_BEGIN && !draft.Active()) {
        if (value >= int(Tool::BRIDGE) &&
            model.curves_.size() < (value == int(Tool::BRIDGE) ? 2u : 1u)) {
            return;
        }
        state.tool_ = ViewportTool::SELECT;
        if (std::ranges::find(tools, Tool(value)) != tools.end()) {
            command = Cmd::SURFACE_TOOL;
        } else {
            bool same = draft.pending_ == Tool(value);
            draft.Clear();
            draft.pending_ = same ? std::nullopt : std::optional{Tool(value)};
            if (draft.pending_ == Tool::BRIDGE) {
                draft.BeginBridge();
            }
            draft.more_ = draft.finder_ = false;
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
            return;
        }
    }
    if (command == Cmd::SURFACE_CREATE && !draft.Active() && value >= int(Tool::BOX) &&
        value <= int(Tool::DISK)) {
        draft.Clear();
        tools   = SurfaceTools(model, op);
        command = Cmd::SURFACE_TOOL;
    }
    if (command == Cmd::SURFACE_DRAW && CircularTool(op.tool_) && op.path_.empty() &&
        !draft.accept_ && value >= int(Tool::CENTER_CIRCLE) && value <= int(Tool::TANGENT_ARC)) {
        if (value == int(Tool::TANGENT_ARC)) {
            draft.Clear();
        } else {
            op.tool_ = Tool(value);
            draft.BeginStroke();
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
            return;
        }
    }
    if ((command == Cmd::SURFACE_DRAW || command == Cmd::SURFACE_TOOL) &&
        value == int(Tool::TANGENT_ARC) && !draft.Active()) {
        if (model.curves_.empty()) return;
        state.tool_ = ViewportTool::SELECT;
        bool disarm = draft.pending_ == Tool::TANGENT_ARC;
        draft.Clear();
        if (!disarm) draft.pending_ = Tool::TANGENT_ARC;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    const bool strokeTool = value >= int(Tool::LINE) && value <= int(Tool::TANGENT_ARC) &&
                            SurfaceOperation{Tool(value)}.Stroke();
    if (command == Cmd::SURFACE_TOOL && !draft.Selected() && strokeTool) {
        command = Cmd::SURFACE_DRAW;
    }
    if ((command == Cmd::SURFACE_DRAW || command == Cmd::SURFACE_TOOL) && !draft.Active() &&
        draft.work_.Locked() && value >= 0 && value <= int(Tool::TANGENT_ARC) &&
        (SurfaceOperation{Tool(value)}.Sketch() || SurfaceOperation{Tool(value)}.Stroke())) {
        state.tool_ = ViewportTool::SELECT;
        draft.BeginDrawing(Tool(value), *item.version_);
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (command == Cmd::SURFACE_DRAW && !draft.Active() && value >= int(Tool::RECTANGLE) &&
        (value <= int(Tool::HEXAGON) || strokeTool)) {
        state.tool_ = ViewportTool::SELECT;
        if (std::ranges::find(tools, Tool(value)) != tools.end()) {
            command = Cmd::SURFACE_TOOL;
        } else {
            bool disarm = draft.pending_ == Tool(value);
            draft.Clear();
            if (!disarm) {
                draft.pending_ = Tool(value);
            }
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
            return;
        }
    }
    if (command == Cmd::SURFACE_EXPORT && !draft.Active() && !state.mesh_busy_) {
        if (value < 0 || value > int(SurfaceExport::FREE)) return;
        const auto scope = SurfaceExport(value);
        const auto extension = scope == SurfaceExport::IGES ? ".iges" : ".step";
        const std::string name = scope == SurfaceExport::PARTS ? "Sr3D-parts"
                               : scope == SurfaceExport::FREE ? "Sr3D-geometry" : "Sr3D";
        UI::FilePickerOptions options;
        options.window_.owner_     = host_->GetWindow();
        options.window_.win32_gpu_ = options_.win32_gpu_;
        options.window_.title_     = Translate("@export");
        options.mode_              = UI::FilePickerMode::SAVE_FILE;
        options.extensions_        = {extension + 1};
        options.filename_          = std::filesystem::path(name + extension);
        auto picker                = UI::FilePickerWindow::Open(
            *app_,
            std::move(options),
            [this,
             weak  = std::weak_ptr<AioView>(view_),
             model = item.version_->surface_,
             scope, extension](UI::FilePickerWindow::Result paths) {
                if (weak.expired() || !paths || paths->empty()) {
                    return;
                }
                auto current = model_.Get();
                if (current.project_busy_ || current.mesh_busy_ || current.importing_) {
                    return;
                }
                auto path = paths->front();
                if (path.extension().empty()) {
                    path.replace_extension(extension);
                }
                if (path.extension() != extension) {
                    current.file_status_ = "@cadExportError";
                    model_.Restore(std::move(current));
                    view_->Update(model_.Get());
                    return;
                }
                current.project_busy_ = current.mesh_busy_ = true;
                current.file_status_                       = "@savingFile";
                model_.Restore(std::move(current));
                view_->Update(model_.Get());
                mesh_worker_ = std::jthread(
                    [model, path, scope, events = events_, ticket = ++mesh_ticket_](std::stop_token stop) {
                        GeometryReady done{ticket, Cmd::SURFACE_EXPORT};
                        try {
                            done.ok_ = WriteSurface(*model, path, scope);
                        } catch (const std::exception&) {
                            done.ok_ = false;
                        }
                        while (!stop.stop_requested()) {
                            auto bus = events.lock();
                            if (!bus || bus->TryPost(done)) {
                                break;
                            }
                            std::this_thread::sleep_for(std::chrono::milliseconds(16));
                        }
                    });
            });
        if (!picker) {
            state.file_status_ = "@cadExportError";
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
        }
        return;
    }
    if (command == Cmd::SURFACE_PIECE || command == Cmd::SURFACE_PLUS) {
        if ((draft.Active() && !draft.InBoolean()) || value < 0 ||
            size_t(value) >= item.version_->surface_->pieces_.size()) {
            return;
        }
        PickSurface(
            {Domain::BODY, uint32_t(value), uint32_t(value), command == Cmd::SURFACE_PLUS}, false);
        return;
    }
    if (command == Cmd::SURFACE_NORMAL) {
        if (draft.work_.Locked() || SelectionPlane(model, op)) {
            if (auto bus = events_.lock()) {
                bus->Publish(FrameView{draft.work_.Locked(), false, true});
            }
        }
        return;
    }
    if (command != Cmd::SURFACE_TYPE && !ViewOption(command)) draft.contact_input_.reset();
    if (command == Cmd::SURFACE_END && draft.RestoreSetbackAngle()) {
        // Re-evaluate the original angle, not a setback rounded for display.
        command = Cmd::SURFACE_TOOL;
        value = int(Tool::ANGLED);
    }
    if (command == Cmd::SURFACE_SETBACK) {
        if (!draft.UseSetbacks(model)) return;
        command = Cmd::SURFACE_SECOND;
    }
    const bool scrubSecond = command == Cmd::SURFACE_SECOND && draft.dragging_;
    const bool scrubDraft = command == Cmd::SURFACE_DRAFT_DRAG && op.SolidExtrude();
    const bool scrubWall = command == Cmd::SURFACE_WALL_DRAG && op.SolidExtrude();
    using Parameter = SurfaceDrag::Parameter;
    const auto parameter = scrubWall ? Parameter::WALL : scrubDraft ? Parameter::DRAFT : Parameter::DISTANCE;
    if ((command == Cmd::SURFACE_DRAG || scrubSecond || scrubDraft || scrubWall) && SurfaceDrag::Supports(op.tool_)) {
        if (!draft.drag_limit_ || draft.drag_limit_->second_ != scrubSecond ||
            draft.drag_limit_->parameter_ != parameter || !draft.dragging_) {
            SurfaceDrag drag{0., scrubSecond, op.TwoSided() && draft.symmetric_};
            drag.parameter_ = parameter;
            if (draft.candidate_ && !draft.running_) drag.anchor_ = drag.Value(op);
            draft.drag_limit_ = drag;
        }
        if (draft.candidate_ && !draft.running_ && draft.drag_limit_->Beyond(value * .001))
            return;
        draft.drag_limit_->bound_ = 0;
        if (!draft.drag_limit_->contacts_ && draft.IndependentContacts() && draft.drag_limit_->anchor_ > 0.)
            value = std::max(1, value);
    } else if (command != Cmd::SURFACE_END && command != Cmd::SURFACE_ACCEPT &&
               !ViewOption(command)) {
        draft.drag_limit_.reset();
    }
    bool commit = false;
    if ((op.bridge_ || op.rebuild_) && command == Cmd::SURFACE_DRAG && !draft.accept_) {
        draft.dragging_ = true;
    } else if (op.bridge_ && command == Cmd::SURFACE_END) {
        draft.dragging_ = false;
    } else if (command >= Cmd::SURFACE_BRIDGE_A && command <= Cmd::SURFACE_REPICK) {
        if (!op.bridge_ || draft.accept_) {
            return;
        }
        auto& spec = *op.bridge_;
        if (command == Cmd::SURFACE_COMB) {
            draft.comb_ = !draft.comb_;
        } else {
            if (command == Cmd::SURFACE_REPICK) {
                if (value < 0 || value > 1 || size_t(value) > op.ids_.size()) {
                    return;
                }
                draft.pending_     = Tool::BRIDGE;
                draft.bridge_slot_ = value;
            } else if (command == Cmd::SURFACE_TRIM) {
                spec.trim_ = !spec.trim_;
            } else if (command == Cmd::SURFACE_CONTINUITY) {
                if (value < 0 || value >= 8) {
                    return;
                }
                spec.ends_[value / 4].order_ = value % 4;
            } else if (command == Cmd::SURFACE_SENSE) {
                if (value < 0 || value > 1) {
                    return;
                }
                auto& sense = spec.ends_[value].forward_;
                sense       = !sense;
            } else if (command == Cmd::SURFACE_BRIDGE_A || command == Cmd::SURFACE_BRIDGE_B) {
                auto& end      = spec.ends_[command == Cmd::SURFACE_BRIDGE_B];
                end.parameter_ = std::clamp(value * .001, 0., 1.);
            } else if (command == Cmd::SURFACE_TENSION_A || command == Cmd::SURFACE_TENSION_B) {
                spec.ends_[command == Cmd::SURFACE_TENSION_B].tension_ =
                    std::clamp(value * .001, .01, 5.);
            } else {
                return;
            }
            if (op != model_.Get().surface_.op_ || command == Cmd::SURFACE_REPICK) {
                draft.UpdateBridge();
            }
        }
    } else if (command == Cmd::SURFACE_ARC_FLIP && !draft.accept_ &&
               CanFlipArc(draft.pending_.value_or(op.tool_))) {
        op.flip_arc_ = !op.flip_arc_;
    } else if (command == Cmd::SURFACE_VERTICAL && !draft.accept_ &&
               CanTiltCircle(draft.pending_.value_or(op.tool_))) {
        op.tilt_circle_ = !op.tilt_circle_;
    } else if (command == Cmd::SURFACE_KNIFE && !draft.accept_ && !CircularTool(op.tool_)) {
        if (draft.pending_ == Tool::LINE || draft.pending_ == Tool::SPLINE) {
            op.knife_ = !op.knife_;
        } else if (
            draft.PointStroke() && !op.plane_ && op.domain_ == Domain::FACE &&
            op.depths_.empty()) {
            op.knife_     = !op.knife_;
            draft.stroke_ = {};
            draft.RefreshStroke(&model);
        } else {
            return;
        }
    } else if (command == Cmd::SURFACE_MORE) {
        draft.more_ = !draft.more_;
        draft.query_.clear();
        draft.cursor_ = 0;
        draft.finder_ = false;
    } else if (
        draft.PointStroke() && !draft.accept_ && !op.path_.empty() &&
        (command == Cmd::SURFACE_STROKE_FIELD || command == Cmd::SURFACE_STROKE_INPUT ||
         command == Cmd::SURFACE_STROKE_AXIS)) {
        auto& input = draft.stroke_;
        if (command == Cmd::SURFACE_STROKE_AXIS) {
            input.Axis(value, draft.Support(model), draft.PlanarStroke());
        } else if (command == Cmd::SURFACE_STROKE_FIELD) {
            if (value < 0) {
                input = {};
            } else if (value < 2) {
                input.Focus(value);
            }
        } else {
            if (CircularTool(op.tool_)) {
                if (input.field_ < 0) input.Focus(CircleFields(op).Next(-1));
                if (op.tool_ == Tool::THREE_ARC && op.path_.size() == 2 && value)
                    input.values_[1 - input.field_].clear();
            }
            input.Type(value);
        }
    } else if (command == Cmd::SURFACE_SPLINE_MODE) {
        if (value < int(SplineMode::THROUGH) || value > int(SplineMode::CONTROL) ||
            !draft.SetSplineMode(SplineMode(value), &model)) {
            return;
        }
    } else if (
        draft.PointStroke() && (command == Cmd::SURFACE_UNPOINT || command == Cmd::SURFACE_U ||
                                command == Cmd::SURFACE_V || command == Cmd::SURFACE_W)) {
        if (draft.accept_) {
            return;
        }
        if (command == Cmd::SURFACE_UNPOINT) {
            draft.stroke_ = {};
            if (!value && op.tool_ == Tool::TANGENT_ARC && op.path_.size() == 1) {
                draft.Clear();
                draft.pending_ = Tool::TANGENT_ARC;
                model_.Restore(std::move(state));
                view_->Update(model_.Get());
                return;
            }
            if (!draft.spline_.Step(op, value != 0, draft.ContinueKnife())) {
                return;
            }
        } else {
            auto index = draft.spline_.selected_;
            if (index >= op.path_.size()) {
                return;
            }
            if (command == Cmd::SURFACE_W && draft.PlanarStroke()) {
                return;
            }
            auto point = op.StrokePoint(index);
            point[command == Cmd::SURFACE_W ? 2 : int(command == Cmd::SURFACE_V)] = value * .001;
            if (!draft.spline_.Set(op, index, point)) {
                return;
            }
        }
        draft.RefreshStroke(&model);
    } else if (
        command == Cmd::SURFACE_UNPOINT && op.Stroke() && !op.path_.empty() && !draft.accept_) {
        op.path_.pop_back();
        draft.RefreshStroke(&model);
    } else if (op.tool_ == Tool::HEXAGON && draft.Drawing() && command == Cmd::SURFACE_SIDES) {
        op.sides_ = std::clamp(op.sides_ + value, 3, 128);
    } else if (op.tool_ == Tool::HEXAGON && draft.Drawing() && command == Cmd::SURFACE_VERTICAL) {
        draft.vertical_ = !draft.vertical_;
    } else if (
        op.tool_ == Tool::HEXAGON && draft.Drawing() && command == Cmd::SURFACE_CIRCUMSCRIBE) {
        draft.circumscribed_ = !draft.circumscribed_;
    } else if (command == Cmd::SURFACE_PAGE && (!draft.Active() || draft.InBoolean())) {
        int last    = (int(item.version_->surface_->pieces_.size()) - 1) / SurfaceDraft::kPageSize;
        draft.page_ = std::clamp(value, 0, last);
    } else if (command == Cmd::SURFACE_COLLAPSE) {
        draft.collapsed_ = !draft.collapsed_;
    } else if (command == Cmd::SURFACE_MATCAP && value >= -1 && value < kSurfaceMatcaps) {
        draft.view_.matcap_ = value;
    } else if (command == Cmd::SURFACE_LENS_RESET) {
        draft.view_.lens_.reset();
    } else if (command == Cmd::SURFACE_FOLD && value >= 0 && value < int(SurfaceSection::COUNT)) {
        auto& folded = draft.view_.folded_[value];
        folded       = !folded;
    } else if (command == Cmd::SURFACE_SNAP) {
        draft.snap_ = !draft.snap_;
    } else if (command == Cmd::SURFACE_PLANAR && !draft.accept_) {
        draft.planar_ = !draft.planar_;
        if (draft.PointStroke()) {
            draft.stroke_ = {};
        }
    } else if (command == Cmd::SURFACE_VISIBILITY) {
        auto& shown = value == 0 ? draft.view_.curves_ : draft.view_.faces_;
        shown       = !shown;
    } else if (command == Cmd::SURFACE_SNAP_KIND) {
        auto& v    = draft.view_;
        auto& flag = value == 0   ? v.snaps_open_
                     : value == 1 ? v.controls_
                     : value == 2 ? v.edges_
                     : value == 3 ? v.curve_points_
                     : value == 4 ? v.face_points_
                                  : v.axes_;
        flag       = !flag;
    } else if (command == Cmd::SURFACE_GRID_STEP) {
        draft.view_.spacing_ = std::clamp(draft.view_.spacing_ + value, 0, 9);
    } else if (command == Cmd::SURFACE_GRID) {
        draft.grid_ = !draft.grid_;
    } else if (
        command == Cmd::SURFACE_MATCH && op.tool_ == Tool::PUSH &&
        std::ranges::find(tools, Tool::RECTANGLE) != tools.end()) {
        draft.matching_ = !draft.matching_;
        draft.engaged_  = true;
    } else if (
        command == Cmd::SURFACE_INPUT && draft.Selected() && !draft.Drawing() &&
        !draft.Immediate()) {
        draft.BeginDimension(value, &model);
    } else if (command == Cmd::SURFACE_WIRE) {
        draft.wire_ = !draft.wire_;
    } else if (command == Cmd::SURFACE_FIND) {
        draft.more_   = false;
        draft.finder_ = !draft.finder_;
        draft.query_.clear();
        draft.cursor_ = 0;
    } else if (command == Cmd::SURFACE_QUERY && draft.finder_) {
        if (!value) {
            if (!draft.query_.empty()) {
                draft.query_.pop_back();
            }
        } else if (draft.query_.size() < 32) {
            draft.query_ += char(value);
        }
        draft.cursor_ = 0;
    } else if (command == Cmd::SURFACE_NEXT && draft.finder_) {
        int count = SurfaceChoices(model, draft).size();
        if (count) {
            draft.cursor_ = std::clamp(draft.cursor_ + value, 0, count - 1);
        }
    } else if (
        command == Cmd::SURFACE_FILTER || command == Cmd::SURFACE_TOGGLE ||
        command == Cmd::SURFACE_CLEAR) {
        if (command == Cmd::SURFACE_CLEAR) {
            draft.Clear();
        } else {
            draft.ApplyFilter(value, command == Cmd::SURFACE_TOGGLE);
            state.tool_ = ViewportTool::SELECT;
        }
    } else if (command == Cmd::SURFACE_CANCEL) {
        if (draft.InCut()) {
            draft.CancelCut();
        } else if (draft.InBoolean()) {
            draft.CancelBoolean();
        } else if (op.tool_ == Tool::OFFSET_CURVE || op.rebuild_) {
            auto ids = op.ids_;
            draft.Clear();
            for (auto id : ids) draft.SelectCurve(model, id, true);
        } else if (draft.pending_ || op.CurveEdit() || op.plane_) {
            draft.Clear();
        } else if (draft.matching_) {
            draft.matching_ = false;
        } else if (op.Sketch() || op.Stroke()) {
            ResetPreview(draft);
            op.profile_.reset();
            op.path_.clear();
            op.depths_.clear();
            op.sides_ = 6;
            op.tool_  = Tool::PUSH;
            op.knife_ = false;
            draft.BeginStroke();
        } else if (
            (draft.Active() || draft.engaged_) && !draft.Immediate() &&
            !(op.tool_ >= Tool::BOX && op.tool_ <= Tool::DISK)) {
            ResetPreview(draft);
        } else {
            draft.Clear();
        }
    } else if (!draft.Selected() && command != Cmd::SURFACE_TOOL && command != Cmd::SURFACE_END) {
        return;
    } else if (command == Cmd::SURFACE_ACCEPT) {
        if (draft.rejected_) return;
        if (draft.running_) {
            draft.accept_ = true;
        } else if (draft.candidate_) {
            state.vertices_ -= item.vertices_;
            state.triangles_ -= item.triangles_;
            item.version_   = draft.candidate_;
            item.vertices_  = item.version_->display_->Vertices().size();
            item.triangles_ = item.version_->cage_->corners_.size() / 3;
            state.vertices_ += item.vertices_;
            state.triangles_ += item.triangles_;
            draft.hidden_ = RemapVisibility(std::move(draft.hidden_), draft.OutputOperation());
            if (draft.before_isolate_) {
                *draft.before_isolate_ =
                    RemapVisibility(std::move(*draft.before_isolate_), draft.OutputOperation());
            }
            if (op.tool_ != Tool::DELETE_PIECE) {
                draft.repeat_ = op.Boolean() ? Tool::UNION : op.tool_;
            }
            const bool offset = op.tool_ == Tool::OFFSET_CURVE;
            auto rebuilt = op.rebuild_ ? op.ids_ : std::vector<uint32_t>{};
            draft.Clear();
            if (!rebuilt.empty()) {
                if (rebuilt.size() == 1) {
                    draft.SelectCurve(*item.version_->surface_, rebuilt.front(), false);
                    draft.Filter(Domain::POINT, false);
                } else {
                    draft.curve_group_ = std::move(rebuilt);
                    draft.Filter(Domain::EDGE, false);
                }
            } else if (offset) {
                const auto& result = *item.version_->surface_;
                draft.SelectCurve(result, uint32_t(result.curves_.size() - 1), false);
                draft.Filter(Domain::EDGE, false);
            }
            commit = true;
        } else {
            return;
        }
    } else if (command == Cmd::SURFACE_END) {
        draft.dragging_ = false;
        if (!draft.running_) draft.drag_limit_.reset();
    } else {
        if (draft.accept_) {
            return;
        }
        if (command == Cmd::SURFACE_EXTENT && op.TwoSided()) {
            draft.ToggleSymmetry();
        } else if (command == Cmd::SURFACE_EXTENT && op.Array()) {
            op.extent_ = !op.extent_;
            if (op.tool_ == Tool::RADIAL_ARRAY && op.extent_ &&
                std::abs(op.amount_ * op.secondary_) == 360.) {
                op.amount_ *= op.secondary_;
            } else if (
                op.tool_ == Tool::RADIAL_ARRAY && !op.extent_ && std::abs(op.amount_) == 360.) {
                op.amount_ /= op.secondary_;
            } else {
                op.amount_ *= op.extent_ ? op.secondary_ - 1. : 1. / (op.secondary_ - 1.);
            }
            draft.digits_.clear();
        } else if (command == Cmd::SURFACE_ROWS && op.Array()) {
            op.rows_ = std::clamp(int(std::round(value * .001)), 1, 64);
        } else if (command == Cmd::SURFACE_PITCH && op.Array()) {
            op.pitch_ = value * .001;
        } else if (
            command == Cmd::SURFACE_CHAIN && op.domain_ == Domain::EDGE && IsBlend(op.tool_)) {
            draft.tangent_ = !draft.tangent_;
            UpdateChain(draft, model);
        } else if (command == Cmd::SURFACE_SWAP && draft.CanSwapDistances()) {
            draft.SwapDistances();
        } else if (
            command == Cmd::SURFACE_SWAP && op.domain_ == Domain::BODY && op.ids_.size() == 2) {
            std::swap(op.ids_[0], op.ids_[1]);
            op.piece_ = op.ids_.front();
        } else if (command == Cmd::SURFACE_TOOL) {
            if (std::ranges::find(tools, Tool(value)) == tools.end()) {
                return;
            }
            state.tool_   = ViewportTool::SELECT;
            draft.finder_ = false;
            const auto converted = IsBlend(op.tool_) ? ChamferParameter(model, op, Tool(value))
                                                     : std::nullopt;
            double keep   = IsBlend(op.tool_) && IsBlend(Tool(value)) ? std::abs(op.amount_) : 0.;
            if (!draft.Selected()) {
                draft.curve_group_.clear();
                draft.curve_.reset();
                draft.curve_point_.reset();
                op.domain_ = Domain::BODY;
                op.ids_    = {0};
                op.axis_   = 0;
                keep       = 20.;
            }
            ResetPreview(draft);
            op.profile_.reset();
            op.path_.clear();
            op.depths_.clear();
            op.pitch_  = 0;
            op.rows_   = 1;
            op.extent_ = false;
            op.sides_  = 6;
            if (!op.Boolean()) {
                op.keep_ = false;
            }
            draft.more_    = false;
            draft.engaged_ = draft.typing_ = true;
            draft.pending_.reset();
            draft.collapsed_ = false;
            op.amount_       = keep;
            op.tool_         = Tool(value);
            UpdateChain(draft, model);
            draft.second_ = op.tool_ == Tool::ANGLED || (op.tool_ == Tool::CONIC && keep > 0);
            op.secondary_ = converted                                  ? *converted
                            : op.tool_ == Tool::ANGLED                 ? 45.
                            : op.tool_ == Tool::CONIC                  ? keep
                            : op.Array()                               ? 8.
                            : op.tool_ == Tool::ASYMMETRIC             ? keep
                            : op.Paired() && !op.TwoSided()            ? 2.
                                                                       : 0.;
            draft.StartFaceExtrusion(model);
            draft.BeginStroke();
            if (op.tool_ == Tool::LINEAR_ARRAY) {
                op.axis_ = 0;
            }
            if (op.tool_ == Tool::RADIAL_ARRAY) {
                op.extent_ = true;
                op.amount_ = 360.;
            }
            if (draft.Immediate()) {
                op.amount_ = 1;
            }
            if (IsPercentage(op.tool_)) {
                op.amount_ = 50.;
            }
            if (op.tool_ == Tool::REVOLVE) {
                op.amount_ = 90.;
            }
            if (op.tool_ == Tool::WEIGHT) {
                op.amount_ = 2.;
            }
        } else if (command == Cmd::SURFACE_REDRAW && op.Sketch()) {
            ResetPreview(draft);
            draft.engaged_ = true;
            op.profile_.reset();
        } else if (command == Cmd::SURFACE_CENTER && draft.Drawing() && op.Sketch()) {
            const auto& face = draft.Support(model);
            auto        size = std::min(face.size_.x, face.size_.y) * .5;
            draft.FinishOutline({0, 0, size, size});
        } else if (op.tool_ == Tool::SPIRAL && command == Cmd::SURFACE_AMOUNT) {
            op.amount_ = std::clamp(value * .001, .125, 32.);
        } else if (draft.Drawing()) {
            return;
        } else if (op.SolidExtrude() && (scrubWall || command == Cmd::SURFACE_WALL)) {
            draft.dragging_ = scrubWall;
            draft.digits_.clear();
            op.extrude_wall_ = value * .001;
        } else if (op.SolidExtrude() && (scrubDraft || command == Cmd::SURFACE_ANGLE)) {
            if (value < -89999 || value > 89999) return;
            draft.dragging_ = scrubDraft;
            draft.digits_.clear();
            op.extrude_draft_ = value * .001;
        } else if (op.profile_ && command >= Cmd::SURFACE_MODE && command <= Cmd::SURFACE_ANGLE) {
            auto&        p      = *op.profile_;
            const double number = value * .001;
            switch (command) {
            case Cmd::SURFACE_MODE:
                if (value < 0 || value > int(ProfileMode::OUTLINE) ||
                    (value < int(ProfileMode::SEPARATE) &&
                     (op.piece_ >= model.pieces_.size() || model.pieces_[op.piece_].kind_ != SurfaceKind::SOLID))) {
                    return;
                }
                p.mode_ = ProfileMode(value);
                if (op.Outline()) op.amount_ = 0.;
                draft.digits_.clear();
                break;
            case Cmd::SURFACE_U: p.u_ = number; break;
            case Cmd::SURFACE_V: p.v_ = number; break;
            case Cmd::SURFACE_WIDTH:
                if (number <= 0.) {
                    return;
                }
                p.width_ = number;
                if (op.tool_ != Tool::RECTANGLE) {
                    p.height_ = number;
                }
                break;
            case Cmd::SURFACE_HEIGHT:
                if (op.tool_ != Tool::RECTANGLE || number <= 0.) {
                    return;
                }
                p.height_ = number;
                break;
            case Cmd::SURFACE_ANGLE: p.angle_ = std::remainder(number, 360.); break;
            default:                 return;
            }
        } else if (op.Through()) {
            return;
        } else if (command == Cmd::SURFACE_SECOND && op.Paired() && !draft.symmetric_) {
            draft.digits_.clear();
            draft.second_ = true;
            op.secondary_ =
                op.Array() ? std::clamp(std::round(value * .001), 2., 64.) : value * .001;
        } else if (command == Cmd::SURFACE_AXIS) {
            if (value < 0 || value > 2 || !UsesAxis(op.tool_) || op.TwoSided()) {
                return;
            }
            draft.engaged_ = draft.typing_ = true;
            draft.digits_.clear();
            op.axis_ = value;
        } else if (command == Cmd::SURFACE_TYPE && !draft.Immediate()) {
            auto& text = draft.digits_;
            if (!AppendNumber(text, value)) {
                return;
            }
            draft.engaged_ = draft.typing_               = true;
            const auto number = std::strtod(text.c_str(), nullptr);
            draft.TypeDimension(number, ChamferDistance(op.tool_, draft.second_));
        } else if (
            (command == Cmd::SURFACE_AMOUNT || command == Cmd::SURFACE_DRAG) &&
            !draft.Immediate()) {
            draft.dragging_ = command == Cmd::SURFACE_DRAG;
            draft.second_   = false;
            draft.engaged_  = true;
            draft.digits_.clear();
            if (draft.dragging_ && draft.drag_limit_) {
                draft.drag_limit_->Apply(op, value * .001);
            } else {
                op.amount_ = value * .001;
            }
        } else {
            return;
        }
        if (op.TwoSided() && draft.symmetric_) {
            op.secondary_ = op.amount_;
        }
        // A first drag or typed depth turns the pending outline into a feature.
        if (op.Outline() && (command == Cmd::SURFACE_TYPE || command == Cmd::SURFACE_DRAG ||
                             command == Cmd::SURFACE_AMOUNT)) {
            op.profile_->mode_ = draft.DepthMode();
        }
        const auto previousMode = draft.extrusion_.mode_;
        draft.extrusion_.Resolve(model, op);
        if (draft.drag_limit_ && previousMode != draft.extrusion_.mode_) {
            // The prior anchor belongs to the other boolean. Start recovery
            // at the support plane instead of publishing that old result.
            draft.drag_limit_->anchor_ = 0.;
            draft.candidate_.reset();
        }
        draft.rejected_ = std::abs(op.amount_) > 1.e6 || std::abs(op.secondary_) > 1.e6 ||
                          (!draft.drag_limit_ && op.TwoSided() && op.amount_ != 0 &&
                           op.amount_ == -op.secondary_);
        draft.running_ = !draft.rejected_ && draft.CompleteNumber() &&
                         !draft.WaitingForContact() &&
                         (op.Stroke() ? op.path_.size() >= 2 && (!op.knife_ || draft.KnifeComplete()) : op.HasExtent()) &&
                         !(op.tool_ == Tool::SCALE && op.amount_ == 1.);
        if (draft.picking_extrude_targets_ ||
            (draft.extrusion_.Combining() && draft.extrusion_.targets_.empty())) {
            draft.running_ = false;
        }
        if (!draft.running_ || !draft.dragging_) {
            draft.candidate_.reset();
        }
    }
    auto before = model_.Get();
    model_.Restore(std::move(state));
    if (commit) {
        Remember(std::move(before));
    }
    EvaluateSurface();
    view_->Update(model_.Get(), model_.Get().surface_.dragging_);
}

void AioController::EvaluateSurface() {
    const auto& state = model_.Get();
    if (!state.SurfaceEditing() || surface_running_ || !state.surface_.running_) {
        return;
    }
    surface_running_ = true;
    surface_worker_ =
        std::jthread([weak      = events_,
                      source    = state.surface_.operands_ ? state.surface_.operands_
                                                           : state.objects_[state.active_].version_,
                      drag      = state.surface_.drag_limit_,
                      motion    = state.surface_.motion_,
                      extrusion = state.surface_.extrusion_,
                      op        = state.surface_.Evaluation()](std::stop_token stop) {
            SurfaceReady result{source, op, {}, motion, {}, extrusion, drag, {}};
            if (motion) {
                result.moved_ = PlaceTools(source, op, *motion);
            }
            const auto& base = motion ? result.moved_ : source;
            if (base && !stop.stop_requested()) {
                auto evaluate = [&](const SurfaceOperation& trial) {
                    if (!extrusion.Combining() && !extrusion.individual_)
                        return EditSurface(*base->surface_, trial);
                    if (extrusion.automatic_) {
                        auto resolved = extrusion;
                        resolved.Resolve(*base->surface_, trial);
                        if (resolved.mode_ != extrusion.mode_) return SurfaceVersion{};
                    }
                    return ExtrudeRegions(*base->surface_, trial, extrusion);
                };
                result.candidate_ = evaluate(op);
                if (!result.candidate_ && drag && !motion) {
                    std::tie(result.candidate_, result.limit_) = drag->Recover(op, evaluate, stop);
                }
            }
            while (!stop.stop_requested()) {
                const auto bus = weak.lock();
                if (!bus || bus->TryPost(result)) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
            }
        });
}

void AioController::FinishSurface(const SurfaceReady& result) {
    surface_running_ = false;
    auto  state      = model_.Get();
    auto& draft      = state.surface_;
    if (!state.SurfaceEditing() || !draft.running_) {
        return;
    }
    const auto& source = draft.operands_ ? draft.operands_ : state.objects_[state.active_].version_;
    const bool sameLimit = result.limit_ && result.drag_ &&
        result.drag_->Matches(result.op_, draft.Evaluation(), *result.limit_);
    if (source != result.source_ || draft.motion_ != result.motion_ ||
        draft.extrusion_ != result.extrusion_ || (!sameLimit && result.op_ != draft.Evaluation()) ||
        draft.drag_limit_ != result.drag_) {
        EvaluateSurface();
        return;
    }
    if (draft.curve_change_) {
        // Commit one curve edit and keep its selection for the next operation.
        draft.curve_change_.reset();
        draft.running_ = draft.accept_ = false;
        if (result.candidate_) {
            auto before                            = state;
            state.objects_[state.active_].version_ = result.candidate_;
            if (result.op_.ChainEdit()) {
                draft.SelectChainResult(*result.candidate_->surface_, result.op_, result.source_->surface_->curves_.size());
            } else {
                draft.curve_ = InspectCurve(*result.candidate_->surface_, result.op_.ids_.front());
            }
            if (result.op_.ReverseCurve() || result.op_.RefineCurve()) draft.curve_point_.reset();
            if (result.op_.RefineCurve()) {
                draft.pending_.reset();
                draft.Filter(Domain::POINT, false);
            }
            model_.Restore(std::move(state));
            Remember(std::move(before));
        } else {
            draft.rejected_ = true;
            model_.Restore(std::move(state));
        }
        view_->Update(model_.Get());
        return;
    }
    if (draft.drag_limit_ && result.candidate_) {
        if (result.limit_) {
            draft.drag_limit_->bound_ = result.drag_->Value(result.op_) > *result.limit_ ? 1 : -1;
            draft.drag_limit_->Apply(draft.op_, *result.limit_);
        }
        draft.drag_limit_->anchor_ = draft.drag_limit_->Value(draft.op_);
    }
    if (!draft.dragging_) draft.drag_limit_.reset();
    draft.candidate_ = result.candidate_;
    draft.moved_     = result.moved_;
    draft.running_   = false;
    draft.rejected_  = !draft.candidate_;
    if (draft.rejected_ && draft.accept_ && ClosedSpline(draft.op_.spline_)) {
        draft.op_.spline_ = draft.OpenSplineMode();
    }
    const bool accept = draft.accept_ && (draft.motion_ ? bool(draft.moved_) : !draft.rejected_);
    draft.accept_     = false;
    model_.Restore(std::move(state));
    if (accept) {
        SurfaceAction(Cmd::SURFACE_ACCEPT, 0);
    } else {
        view_->Update(model_.Get(), model_.Get().surface_.dragging_);
    }
}

bool AioController::SurfaceKey(const UI::KeyEvent& key) {
    const auto& current = model_.Get().surface_;
    if (auto navigation = SurfaceNavigation(current, key, model_.Get().ViewPerspective())) {
        const auto [command, value] = *navigation;
        if (command == Cmd::SURFACE_NORMAL || command == Cmd::SURFACE_PLANE) {
            SurfaceAction(command, value);
        } else if (key.symbol_ == ' ' && command == Cmd::VIEW_FRAME) {
            if (auto events = events_.lock()) {
                events->Publish(FrameView{.face_normal_ = true});
            }
        } else {
            view_->Publisher()(command, value);
        }
        return true;
    }
    if (auto action = SurfaceShortcutAction(current, key)) {
        auto [command, value] = *action;
        if (command == Cmd::IMPORT_MODEL || command == Cmd::PROJECT_OPEN) {
            view_->Publisher()(command, value);
        } else if (command == Cmd::SURFACE_TOOL && value == int(Tool::DELETE_PIECE)) {
            const auto& state = model_.Get();
            if (state.objects_[state.active_].version_->surface_->pieces_.size() > 1) {
                SurfaceAction(command, value);
                const auto& pending = model_.Get().surface_;
                if (pending.op_.tool_ == Tool::DELETE_PIECE &&
                    (pending.running_ || pending.candidate_)) {
                    SurfaceAction(Cmd::SURFACE_ACCEPT, 0);
                }
            }
        } else {
            SurfaceAction(command, value);
        }
        return true;
    }
    if (!current.finder_ && current.ShortcutNumbers() && !current.InBoolean() &&
        SurfaceNumberChord(key) && SurfaceKeypad(key) < 0) {
        SurfaceAction(Cmd::SURFACE_CONVERT, key.symbol_ - '0');
        return true;
    }
    if (SurfaceMeasureKey(key)) {
        if (!current.Active() && !current.pending_ && !current.InBoolean() && !current.finder_) {
            view_->Publisher()(
                Cmd::TOOL,
                int(model_.Get().tool_ == ViewportTool::MEASURE ? ViewportTool::SELECT
                                                                : ViewportTool::MEASURE));
        }
        return true;
    }
    if ((key.control_ || key.super_) && (key.symbol_ == 'z' || key.symbol_ == 'Z') &&
        model_.Get().surface_.op_.Stroke()) {
        if (!key.shift_ || model_.Get().surface_.PointStroke()) {
            SurfaceAction(Cmd::SURFACE_UNPOINT, key.shift_ ? 1 : 0);
        }
        return true;
    }
    if (key.control_ || key.super_ || key.alt_) {
        return false;
    }
    const auto& draft = model_.Get().surface_;
    auto        k     = key.symbol_;
    if (k >= 0xffb0 && k <= 0xffb9) {
        k = '0' + k - 0xffb0;
    }
    if (k == 0xffae) {
        k = '.';
    }
    if (k == 0xffad) {
        k = '-';
    }
    const bool enter = k == 10 || k == 13 || k == 0xff0d || k == 0xff8d;
    if (k >= 'a' && k <= 'z') {
        k -= 32;
    }
    auto send = [&](Cmd cmd, int value = 0) {
        SurfaceAction(cmd, value);
        return true;
    };
    if (draft.InsertingKnot()) {
        if (k == 27 || k == 0xff1b) return send(Cmd::SURFACE_CANCEL);
        if (enter) return send(Cmd::SURFACE_ACCEPT);
        return true;
    }
    if (draft.finder_) {
        if (k == 27 || k == 0xff1b) {
            return send(Cmd::SURFACE_FIND);
        }
        if (k == 8 || k == 0xff08) {
            return send(Cmd::SURFACE_QUERY);
        }
        if (k == 0xff52 || k == 0xff54 || k == 0xf700 || k == 0xf701 || k == 9 || k == 0xff09) {
            return send(Cmd::SURFACE_NEXT, k == 0xff52 || k == 0xf700 || key.shift_ ? -1 : 1);
        }
        if (enter) {
            return send(Cmd::SURFACE_CHOOSE, draft.cursor_);
        }
        if ((k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9') || k == ' ') {
            return send(Cmd::SURFACE_QUERY, k);
        }
        return true;
    }
    if ((k == 27 || k == 0xff1b) && model_.Get().tool_ == ViewportTool::MEASURE) {
        view_->Publisher()(Cmd::TOOL, int(ViewportTool::SELECT));
        return true;
    }
    if (draft.more_ && (k == 27 || k == 0xff1b)) {
        return send(Cmd::SURFACE_MORE);
    }
    if (draft.InCut()) {
        if (k == 27 || k == 0xff1b) {
            return send(Cmd::SURFACE_CANCEL);
        }
        if (enter && !draft.accept_) {
            if (!draft.picking_tools_ && draft.op_.cut_->tools_.empty() && draft.Selected()) {
                return send(Cmd::SURFACE_CUT_ROLE, 1);
            }
            return send(Cmd::SURFACE_ACCEPT);
        }
        return true;
    }
    if (draft.InBoolean()) {
        if (!key.shift_ && !draft.motion_ && (k == 'G' || k == 'R' || k == 'S')) {
            return send(
                Cmd::SURFACE_BOOL_MOTION,
                int(k == 'G'   ? Tool::MOVE
                    : k == 'R' ? Tool::ROTATE
                               : Tool::SCALE));
        }
        if (draft.motion_) {
            if (draft.motion_->kind_ != Tool::SCALE && (k == 'X' || k == 'Y' || k == 'Z')) {
                return send(Cmd::SURFACE_AXIS, k - 'X');
            }
            if (k == 8 || k == 0xff08) {
                return send(Cmd::SURFACE_TYPE);
            }
            if ((k >= '0' && k <= '9') || k == '-' || k == '.' || k == ',') {
                return send(Cmd::SURFACE_TYPE, k == ',' ? '.' : k);
            }
            if (enter) {
                return send(Cmd::SURFACE_ACCEPT);
            }
            if (k == 27 || k == 0xff1b) {
                return send(Cmd::SURFACE_CANCEL);
            }
            return true;
        }
        if (k == 'Q') {
            return send(Cmd::SURFACE_BOOL_MODE, key.shift_ ? 3 : 0);
        }
        if (k == 'W' && !key.shift_) {
            return send(Cmd::SURFACE_BOOL_MODE, 1);
        }
        if (k == 'E' && key.shift_) {
            return send(Cmd::SURFACE_BOOL_MODE, 2);
        }
        if (k == 'T' && !key.shift_) {
            return send(Cmd::SURFACE_KEEP);
        }
        if (k == 27 || k == 0xff1b) {
            return send(Cmd::SURFACE_CANCEL);
        }
        if (enter) {
            return send(Cmd::SURFACE_ACCEPT);
        }
        return true;
    }
    if (draft.Drawing() && draft.op_.tool_ == Tool::HEXAGON) {
        if (k == 0xff52 || k == 0xf700) {
            return send(Cmd::SURFACE_SIDES, 1);
        }
        if (k == 0xff54 || k == 0xf701) {
            return send(Cmd::SURFACE_SIDES, -1);
        }
        if (k == 'V') {
            return send(Cmd::SURFACE_VERTICAL);
        }
        if (k == 'C') {
            return send(Cmd::SURFACE_CIRCUMSCRIBE);
        }
    }
    if (draft.op_.Outline() && !key.shift_ && (k == 'E' || k == 'D')) {
        return send(Cmd::SURFACE_MODE, int(draft.DepthMode()));
    }
    if (!draft.Active() && !key.shift_ && k == 'E' &&
        (draft.op_.TwoSided() || draft.curve_ || !draft.Selected())) {
        return send(Cmd::SURFACE_TOOL, int(Tool::EXTRUDE));
    }
    if (draft.PickingExtrusion()) return true;
    if (draft.op_.TwoSided() && draft.engaged_) {
        if (draft.op_.SolidExtrude()) {
            if (k == 'Q') {
                return send(
                    Cmd::SURFACE_MODE, int(key.shift_ ? ExtrudeMode::SLICE : ExtrudeMode::UNION));
            }
            if (k == 'W' && !key.shift_) {
                return send(Cmd::SURFACE_MODE, int(ExtrudeMode::CUT));
            }
            if (k == 'E' && key.shift_) {
                return send(Cmd::SURFACE_MODE, int(ExtrudeMode::INTERSECTION));
            }
            if (k == 'B' && !key.shift_) {
                return send(Cmd::SURFACE_MODE, int(ExtrudeMode::NEW_BODY));
            }
            if (k == 'T' && !key.shift_) {
                return send(Cmd::SURFACE_KEEP);
            }
            if (draft.picking_extrude_targets_) {
                if (enter) {
                    return send(Cmd::SURFACE_BOOL_ROLE);
                }
                if (k == 27 || k == 0xff1b) {
                    return send(Cmd::SURFACE_MODE, int(ExtrudeMode::NEW_BODY));
                }
                return true;
            }
        }
        if (k == 'S' && !key.shift_) {
            return send(Cmd::SURFACE_EXTENT);
        }
        if (k == 9 || k == 0xff09) {
            return send(Cmd::SURFACE_INPUT, draft.second_ ? 0 : 1);
        }
        if (enter && !draft.digits_.empty()) {
            return send(Cmd::SURFACE_INPUT, -1);
        }
    }
    if (!draft.Active()) {
        if (key.shift_ && k == 'B') {
            return send(Cmd::SURFACE_BEGIN, int(Tool::BRIDGE));
        }
        if (key.shift_ && k == 'A') {
            return send(Cmd::SURFACE_DRAW, int(Tool::LINE));
        }
        if (key.shift_ && k == 'D') {
            return send(Cmd::SURFACE_TOOL, int(Tool::COPY));
        }
        if (key.shift_ && k == 'P') {
            return send(Cmd::SURFACE_TOOL, int(Tool::SWEEP));
        }
        if (!key.shift_ && k == 'Q') {
            return send(Cmd::SURFACE_BEGIN, int(Tool::UNION));
        }
        if (!key.shift_ && k == 'T') {
            return send(Cmd::SURFACE_BEGIN, int(Tool::TRIM));
        }
        if (!key.shift_ && k == 'L' && draft.op_.domain_ == Domain::EDGE &&
            draft.seeds_.size() == 2) {
            return send(Cmd::SURFACE_TOOL, int(Tool::RULED));
        }
    }
    if (!key.shift_ && k == 'N' &&
        (draft.work_.Locked() || draft.op_.domain_ == Domain::FACE ||
         draft.op_.domain_ == Domain::POINT)) {
        return send(Cmd::SURFACE_NORMAL);
    }
    if (k == 'F' && key.shift_) {
        return send(Cmd::SURFACE_MORE);
    }
    if (k == 'F') {
        return send(Cmd::SURFACE_FIND);
    }
    const auto drawing = draft.pending_.value_or(draft.op_.tool_);
    if (k == 'D' && CanFlipArc(drawing)) return send(Cmd::SURFACE_ARC_FLIP);
    if (k == 'V' && CanTiltCircle(drawing)) return send(Cmd::SURFACE_VERTICAL);
    if (k == 'K' && !CircularTool(drawing) &&
        (draft.PointStroke() || draft.pending_ == Tool::LINE || draft.pending_ == Tool::SPLINE)) {
        return send(Cmd::SURFACE_KNIFE);
    }
    if (draft.PointStroke() && !draft.accept_) {
        if (k == 0xffe1 || k == 0xffe2) {
            return view_->ToggleStrokeReference();
        }
        const auto& input = draft.stroke_;
        if ((k == 27 || k == 0xff1b) && (input.field_ >= 0 || input.Locked())) {
            return send(Cmd::SURFACE_STROKE_FIELD, -1);
        }
        if ((draft.KnifeComplete() || draft.FixKnifeStart()) && (k == 'X' || k == 'Y' || k == 'Z' ||
            (drawing == Tool::LINE && (k == 9 || k == 0xff09 || (k >= '0' && k <= '9') ||
                                       k == '.' || k == ',' || k == '-')))) return true;
        if (!draft.op_.path_.empty() && (k == 'X' || k == 'Y' || k == 'Z')) {
            return send(Cmd::SURFACE_STROKE_AXIS, k - 'X');
        }
        if (draft.op_.tool_ == Tool::LINE || CircularTool(draft.op_.tool_)) {
            if (k == 9 || k == 0xff09) {
                return send(Cmd::SURFACE_STROKE_FIELD,
                            CircularTool(drawing) ? CircleFields(draft.op_).Next(input.field_)
                                                   : (input.field_ == 0 ? 1 : 0));
            }
            if (k == 8 || k == 0xff08) {
                return send(input.field_ >= 0 ? Cmd::SURFACE_STROKE_INPUT : Cmd::SURFACE_UNPOINT);
            }
            if ((k >= '0' && k <= '9') || k == '.' || k == ',' || k == '-') {
                return send(Cmd::SURFACE_STROKE_INPUT, k == ',' ? '.' : k);
            }
            if (enter && (input.field_ >= 0 || !input.values_[0].empty() ||
                          !input.values_[1].empty()) &&
                !draft.op_.path_.empty()) {
                if (!input.Valid()) {
                    return true;
                }
                const auto& state = model_.Get();
                const auto& plane =
                    draft.Support(*state.objects_[state.active_].version_->surface_);
                auto        last = draft.StrokeAnchor();
                SurfacePick hit;
                auto cursor = view_->StrokeCursor(input.axis_).value_or(last);
                auto target = input.Target(plane, last, cursor);
                if (CircularTool(drawing)) {
                    auto pick = CircularTarget(draft.op_, input, plane, cursor);
                    if (!pick) return true;
                    target = pick->point_;
                    hit.flip_arc_ = pick->flip_;
                }
                hit.point_  = glm::dvec2(target);
                hit.height_ = target.z;
                PickSurface(hit, true);
                return true;
            }
        }
    }
    if (k == 27 || k == 0xff1b) {
        if (draft.Selected() || draft.pending_ || draft.curve_ || !draft.curve_group_.empty()) {
            return send(Cmd::SURFACE_CANCEL);
        }
        return !draft.work_.Locked() || send(Cmd::SURFACE_PLANE);
    }
    if (enter) {
        return draft.Active() && send(Cmd::SURFACE_ACCEPT);
    }
    if (drawing == Tool::LINE || CircularTool(drawing)) {
        return true;
    }
    if (draft.UsingSpline()) {
        if (k == 9 || k == 0xff09) {
            return send(
                Cmd::SURFACE_SPLINE_MODE,
                int(draft.spline_mode_ == SplineMode::CONTROL ? SplineMode::THROUGH
                                                              : SplineMode::CONTROL));
        }
        if (!draft.pending_ && (k == 8 || k == 0xff08)) {
            return send(Cmd::SURFACE_UNPOINT);
        }
        return true;
    }
    if (k == 9 || k == 0xff09) {
        if (draft.op_.Paired() && draft.engaged_) {
            return send(Cmd::SURFACE_INPUT, draft.second_ ? 0 : 1);
        }
        return send(Cmd::SURFACE_FILTER);
    }
    if (k == '5' && draft.ShortcutNumbers()) {
        return send(Cmd::SURFACE_FILTER, 5);
    }
    if (k >= '1' && k <= '4' && draft.ShortcutNumbers()) {
        return send(key.shift_ ? Cmd::SURFACE_TOGGLE : Cmd::SURFACE_FILTER, k - '0');
    }
    if (!key.shift_ && draft.IndependentContacts() && (k == 'C' || k == 'D')) {
        return send(Cmd::SURFACE_INPUT, k);
    }
    if (auto blend = BlendShortcut(draft, k, key.shift_)) {
        return send(Cmd::SURFACE_TOOL, int(*blend));
    }
    if (!IsBlend(draft.op_.tool_) && draft.op_.domain_ == Domain::EDGE && !key.shift_ &&
        (k == 'C' || k == 'A')) {
        return send(Cmd::SURFACE_TOOL, int(k == 'C' ? Tool::CHAMFER : Tool::ANGLED));
    }
    if (!draft.Active() && !key.shift_ && k == 'A') {
        return send(Cmd::SURFACE_ALL);
    }
    if (draft.ShortcutNumbers() && !key.shift_ && k == 'C') {
        return send(Cmd::SURFACE_BEGIN, int(Tool::SLICE));
    }
    if (k == 'D' && !key.shift_ && draft.Selected()) {
        return send(Cmd::SURFACE_INPUT);
    }
    if (!key.shift_ && k == 'M' && draft.op_.tool_ == Tool::PUSH && draft.Selected()) {
        return send(Cmd::SURFACE_MATCH);
    }
    if (!draft.Active() && key.shift_ && k == 'C') {
        return send(Cmd::SURFACE_DRAW, int(Tool::CENTER_CIRCLE));
    }
    if (key.shift_ && k >= 'A' && k <= 'Z') {
        return true;
    }
    if (draft.Selected() && !draft.Immediate()) {
        if (k == 8 || k == 0xff08) {
            return send(Cmd::SURFACE_TYPE);
        }
        if ((k >= '0' && k <= '9') || k == '-' || k == '.' || k == ',') {
            return send(Cmd::SURFACE_TYPE, k == ',' ? '.' : k);
        }
        if (k == 'X' || k == 'Y' || k == 'Z') {
            return send(Cmd::SURFACE_AXIS, k - 'X');
        }
        if (k == 'B') {
            return send(Cmd::SURFACE_TOOL, int(Tool::ROUND));
        }
        if (k == 'E') {
            return send(
                Cmd::SURFACE_TOOL,
                int(Tool::EXTRUDE));
        }
        if (k == 'G') {
            return send(Cmd::SURFACE_TOOL, int(Tool::MOVE));
        }
        if (k == 'R') {
            return send(Cmd::SURFACE_TOOL, int(Tool::ROTATE));
        }
        if (k == 'S') {
            return send(Cmd::SURFACE_TOOL, int(Tool::SCALE));
        }
    }
    // Keep unassigned letters out of object and mesh shortcut handlers.
    return (k >= 'A' && k <= 'Z') || k == 8 || k == 0xff08 || k == 0xffff || k == 127;
}
}
