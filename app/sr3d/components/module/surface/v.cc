/** @file v.cc
 * @brief Use the edit workspace's tool strip and property sections for contextual CAD tools.
 */
#include "v.h"
#include "palette.h"
#include "../base/toolbar-menu.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "../button/v.h"
#include "../action-layer/v.h"
#include "../section/v.h"
#include "../section-header/v.h"
#include "../sculpt-matcap/v.h"
#include "../camera-settings/v.h"
#include "../property-cell/v.h"
#include "../transform-field/v.h"
#include "../tool-rail/m.h"
#include "../toggle-cell/v.h"
#include <cmath>
#include <format>

namespace XOS::Sr3d::Detail {
namespace {
using D = SurfaceDomain;
using T = SurfaceTool;
using C = Command;
using SurfaceLabels::icons;
using SurfaceLabels::titles;
constexpr std::array names{"@cadAuto", "@point", "@line", "@face", "@cadBody"};
constexpr std::array symbols{
    "cad-auto",
    "cad-pick-point",
    "cad-pick-edge",
    "cad-pick-face",
    "cad-pick-body"};
constexpr std::array shortcuts{"Tab", "1", "2", "3", "4"};

T Current(const SurfaceOperation& op) {
    return op.tool_ == T::ROUND && op.amount_ < 0 ? T::CHAMFER : op.tool_;
}

// Keep both readouts on the focused dimension after a drag or Tab, even
// when the temporary keyboard buffer has been cleared.
std::string ActiveNumber(const SurfaceDraft& draft) {
    if (!draft.digits_.empty()) {
        if (ChamferDistance(draft.op_.tool_, draft.second_) && draft.digits_.front() != '-') {
            return "-" + draft.digits_;
        }
        return draft.digits_;
    }
    const auto& op = draft.op_;
    return std::format("{:.3f}", SurfaceReadout(op, draft.second_ && op.Paired()));
}

std::string_view ActiveUnit(const SurfaceDraft& draft) {
    if (draft.second_ && draft.op_.Paired()) {
        if (draft.op_.Array()) {
            return "";
        }
        return draft.op_.tool_ == T::ANGLED ? "°" : "mm";
    }
    return SurfaceUnit(draft.op_.tool_);
}

Node ToolButton(
    T                   tool,
    const SurfaceDraft& draft,
    const Dispatch&     send,
    bool                text,
    bool                toolbar = false) {
    const auto i        = int(tool);
    const bool selected = draft.engaged_ && Current(draft.op_) == tool;
    const auto action   = Bind(send, C::SURFACE_TOOL, i);
    auto       node = text ? Button(titles[i], action, icons[i], selected ? kBlue : "transparent")
                           : Glyph(icons[i], titles[i], action, selected);
    return node.IconSize(kToolbarIconSize)
        .Id((toolbar ? "tip-" : "cad-") + std::string(titles[i]))
        .Enabled(!draft.accept_);
}

Node Hint(Key text, bool error = false) {
    return Label(text, kCaptionSize, error ? Tone("#ffbd72", "#9a4705") : kMuted)
        .Attr("wrap", true)
        .Height("auto");
}

Node Scalar(
    const char*,
    const char*,
    std::string_view,
    double,
    C,
    const Dispatch&,
    bool locked   = false,
    bool negative = false);

Node ScalarField(
    const char*      caption,
    const char*      id,
    std::string_view unit,
    double           amount,
    C                command,
    const Dispatch&  send,
    bool             locked   = false,
    bool             negative = false,
    std::optional<T> dimension = {}) {
    auto field = Build::Column().Height(28).Radius(6).Attr(
        "box-shadow",
        Tone(
            "0 1.5px 2px #52000000, 0 0.5px 0 #6b000000",
            "0 1.5px 2px #1c17283d, 0 0.5px 0 #2d273d55"));
    {
        field.Children(Build::Column().Height(28).OnCreate<UI::ElementGroup>(
            [send,
             command,
             amount,
             caption,
             id,
             locked,
             negative,
             dimension,
             compact = unit.empty(),
             degrees = unit == "°"](UI::ElementGroup& host) {
                auto control = std::make_shared<TransformField>(id, Translate(caption));
                control->SetAttribute("padding-right", compact ? "5" : "24");
                control->SetAttribute("background", Tone("#393a3f", "#fcfcfd"));
                control->SetAttribute("hover-background", Tone("#45474e", "#ffffff"));
                control->SetAttribute(
                    "box-shadow",
                    Tone(
                        "inset 0 1px 0 #2affffff, inset 0 -1px 0 #27000000",
                        "inset 0 1px 0 #ffffffff, inset 0 -1px 0 #13263753"));
                control->SetAttribute("focus-border-color", Tone("#65aaff", "#2471d9"));
                if (auto editor = control->FindViewById(std::string(id) + "-editor")) {
                    editor->SetAttribute("focus-background", Tone("#27364a", "#f5f9ff"));
                    editor->SetAttribute("focus-border-color", Tone("#65aaff", "#2471d9"));
                    editor->SetAttribute("border-width", "1");
                }
                host.AddChild(control);
                if (locked) {
                    control->Present(float(amount),true,true);
                    control->SetAttribute("opacity","0.52");
                    return;
                }
                control->BindScalar(float(amount), [send, command](float value) {
                    if (std::isfinite(value)) {
                        send(command, int(std::round(std::clamp(value, -1.e6f, 1.e6f) * 1000)));
                    }
                });
                if (negative)
                    control->AllowUnsignedMagnitude();
                if (std::string_view(id) == "surface-value" || command == C::SURFACE_SECOND) {
                    const bool second = command == C::SURFACE_SECOND;
                    // Use the same live preview path as the viewport handle. The
                    // field sends its original value on cancelled pointer capture.
                    control->SetScalarScrub(
                        -1.e6f,
                        negative ? 0.f : 1.e6f,
                        degrees ? .5f : .1f,
                        [send, second, dimension, negative, weak = std::weak_ptr(control),
                         started = std::make_shared<bool>(false)](float next, bool final) {
                            if (!*started && second) {
                                send(C::SURFACE_INPUT, 2);
                            }
                            *started = true;
                            int ticks = int(std::round(next * 1000.));
                            // Leave typed dimensions and the original value on cancel untouched.
                            if (dimension && !final) {
                                const int sign = negative ? -1 : 1;
                                const int bounded = sign * SurfaceDrag::Constrain(*dimension, second, sign * ticks);
                                if (bounded != ticks) {
                                    if (auto field = weak.lock())
                                        field->PresentScrub(float(bounded * .001), ticks > bounded ? 1 : -1);
                                    ticks = bounded;
                                }
                            }
                            send(second ? C::SURFACE_SECOND : C::SURFACE_DRAG, ticks);
                            if (final) {
                                *started = false;
                                send(C::SURFACE_END, 0);
                            }
                        });
                } else if (command == C::SURFACE_REBUILD_TOLERANCE ||
                           (command >= C::SURFACE_REBUILD_COUNT && command <= C::SURFACE_REBUILD_WEIGHT)) {
                    const bool weight = command == C::SURFACE_REBUILD_WEIGHT;
                    const bool tolerance = command == C::SURFACE_REBUILD_TOLERANCE;
                    const bool degree = command == C::SURFACE_REBUILD_DEGREE;
                    const bool count = command == C::SURFACE_REBUILD_COUNT;
                    control->SetScalarScrub(
                        weight ? 0.f : tolerance ? .001f : count ? 2.f : 1.f,
                        weight ? 1.f : tolerance ? 1.e6f : degree ? 16.f : count ? 512.f : 511.f,
                        weight ? .01f : tolerance ? .001f : .2f,
                        [send, command, integer = !weight && !tolerance, weak = std::weak_ptr(control),
                         started = std::make_shared<bool>(false)](float next, bool final) {
                            if (!*started) {
                                *started = true;
                                send(C::SURFACE_DRAG, 0);
                            }
                            if (integer) {
                                next = std::round(next);
                                if (auto field = weak.lock()) field->Present(next, true, false);
                            }
                            send(command, int(std::round(next * 1000.)));
                            if (final) {
                                *started = false;
                                send(C::SURFACE_END, 0);
                            }
                        });
                } else if (command == C::SURFACE_WALL) {
                    control->SetScalarScrub(-1.e6f, 1.e6f, .1f, [send](float next, bool final) {
                        send(C::SURFACE_WALL_DRAG, int(std::round(next * 1000.)));
                        if (final) send(C::SURFACE_END, 0);
                    });
                } else if (std::string_view(id) == "cad-extrude-draft") {
                    control->SetScalarScrub(-89.999f, 89.999f, .5f, [send](float next, bool final) {
                        send(C::SURFACE_DRAFT_DRAG, int(std::round(next * 1000.)));
                        if (final) send(C::SURFACE_END, 0);
                    });
                } else if (command >= C::SURFACE_BRIDGE_A && command <= C::SURFACE_TENSION_B) {
                    const bool tension = command >= C::SURFACE_TENSION_A;
                    control->SetScalarScrub(
                        tension ? .01f : 0.f,
                        tension ? 5.f : 1.f,
                        tension ? .01f : .005f,
                        [send, command, started = std::make_shared<bool>(false)](
                            float next, bool final) {
                            if (!*started) {
                                *started = true;
                                send(C::SURFACE_DRAG, 0);
                            }
                            send(command, int(std::round(next * 1000)));
                            if (final) {
                                *started = false;
                                send(C::SURFACE_END, 0);
                            }
                        });
                }
            }));
    }
    if (!unit.empty()) {
        field.Children(Label(unit, kCaptionSize, kMuted)
                           .Width(22)
                           .Attr("position", "absolute")
                           .Attr("right", 4)
                           .Attr("top", 4));
    }
    return field;
}

Node Scalar(
    const char*      caption,
    const char*      id,
    std::string_view unit,
    double           amount,
    C                command,
    const Dispatch&  send,
    bool             locked,
    bool             negative) {
    auto field = ScalarField(caption, id, unit, amount, command, send, locked, negative);
    field.Width("58%");
    return PropertyCell(caption, std::move(field));
}

Node Dimension(const SurfaceDraft& draft, const Dispatch& send, bool second = false, bool compact = false) {
    const auto& op      = draft.op_;
    const bool  knot    = IsPercentage(op.tool_);
    const auto  caption = second                    ? (op.tool_ == T::ANGLED     ? "@cadAngle"
                                                       : op.Array()              ? "@count"
                                                       : op.tool_ == T::VARIABLE ? "@cadEndRadius"
                                                                                 : "@cadSecond")
                          : op.tool_ == T::VARIABLE ? "@radius"
                          : op.Sketch()             ? "@depth"
                          : op.tool_ >= T::BOX && op.tool_ <= T::DISK    ? "@size"
                          : op.tool_ == T::WEIGHT                        ? "@cadWeight"
                          : op.tool_ == T::BORE                          ? "@radius"
                          : IsAngle(op.tool_)                            ? "@rotation"
                          : op.tool_ == T::SCALE                         ? "@scale"
                          : knot                                         ? "@position"
                          : Current(op) == T::ROUND || op.tool_ == T::G2 ? "@radius"
                                                                         : "@meshDistance";
    const auto  unit    = second ? (op.tool_ == T::ANGLED ? "°"
                                    : op.Array()          ? ""
                                                          : "mm")
                                 : SurfaceUnit(op.tool_);
    Dispatch update = send;
    if (second && op.TwoSided()) {
        // The viewport works in outward handle travel. Numeric fields share
        // one signed axis, including when a field is scrubbed or cancelled.
        update = [send](C command, int value) {
            send(command, command == C::SURFACE_SECOND ? -value : value);
        };
    }
    if (ChamferDistance(op.tool_, second)) {
        update = [send](C command, int value) {
            if (command == C::SURFACE_DRAG || command == C::SURFACE_SECOND ||
                command == C::SURFACE_AMOUNT) {
                value = std::abs(value);
            }
            send(command, value);
        };
    }
    auto field = ScalarField(
        caption,
        second ? "surface-second" : "surface-value",
        unit,
        SurfaceReadout(op, second),
        second ? C::SURFACE_SECOND : C::SURFACE_AMOUNT,
        update,
        second && draft.symmetric_,
        ChamferDistance(op.tool_, second),
        op.tool_);
    if (compact) return field.Grow(1).Attr("flex-basis", 0);
    field.Width("58%");
    return PropertyCell(caption, std::move(field));
}

Node RectangleModes(const SurfaceDraft& draft, const Dispatch& send) {
    auto row = Row(2).Padding(2).Radius(7).Background(Tone("#18181b", "#eef0f3"));
    constexpr const char* labels[] = {"@cadRectCornerMode", "@cadRectCenterMode", "@cadRectThreeMode"};
    for (int i = 0; i < 3; ++i) {
        row.Children(Button(labels[i], Bind(send, C::SURFACE_RECTANGLE, i), "",
                            int(draft.rectangle_) == i ? kBlue : "transparent")
                         .Height(26).Radius(5).Grow(1).Attr("flex-basis", 0)
                         .PaddingHorizontal(2).Id("cad-rect-mode-" + std::to_string(i)));
    }
    return row;
}

Node SplineModes(const SurfaceDraft& draft, const Dispatch& send) {
    auto modes = Row(2).Padding(2).Radius(7).Background(Tone("#18181b", "#eef0f3"));
    for (auto mode : {SplineMode::THROUGH, SplineMode::CONTROL}) {
        const bool control = mode == SplineMode::CONTROL;
        modes.Children(Button(
                           control ? "@cadControlPoint" : "@cadThroughPoint",
                           Bind(send, C::SURFACE_SPLINE_MODE, int(mode)),
                           "",
                           draft.spline_mode_ == mode ? kBlue : "transparent")
                           .Height(26)
                           .Radius(5)
                           .Grow(1)
                           .Attr("flex-basis", 0)
                           .PaddingHorizontal(2)
                           .Id(control ? "cad-control" : "cad-through"));
    }
    return modes;
}

Node CircleTools(T tool, const Dispatch& send, bool curves) {
    auto row = Row(3).Padding(2).Radius(6).Background(Tone("#18181b", "#eef0f3"));
    for (auto t :
         {T::CENTER_CIRCLE,
          T::DIAMETER_CIRCLE,
          T::THREE_CIRCLE,
          T::CENTER_ARC,
          T::THREE_ARC,
          T::TANGENT_ARC}) {
        const int i = int(t);
        row.Children(Glyph(icons[i], titles[i], Bind(send, C::SURFACE_DRAW, i), tool == t)
                         .Id("tip-" + std::string(titles[i]))
                         .Enabled(t != T::TANGENT_ARC || curves)
                         .Height(28)
                         .IconSize(17)
                         .Grow(1)
                         .Attr("flex-basis", 0));
    }
    return row;
}

Node SplineControls(const SurfaceDraft& draft, const Dispatch& send, bool curves) {
    const auto& op       = draft.op_;
    const auto& edit     = draft.spline_;
    auto        rows     = Build::Column().Gap(7);
    const bool  line     = op.tool_ == T::LINE;
    const bool  circular = CircularTool(op.tool_);
    if (circular && op.path_.empty()) {
        rows.Children(CircleTools(op.tool_, send, curves));
    }
    if (op.tool_ == T::SPLINE) rows.Children(SplineModes(draft, send));
    rows.Children(Row(5).Height(25).Children(
        Label("@point"),
        Label(circular ? std::format("{} / {}", op.path_.size(), CircularClicks(op.tool_))
                       : op.path_.empty() ? "0" : std::format("{} / {}", edit.selected_ + 1, op.path_.size())),
        Space(),
        Glyph("chevron-left", "@undo", Bind(send, C::SURFACE_UNPOINT, 0))
            .Id("cad-undo-point")
            .Enabled(edit.CanUndo(op)),
        Glyph("chevron-right", "@redo", Bind(send, C::SURFACE_UNPOINT, 1))
            .Id("cad-redo-point")
            .Enabled(edit.CanRedo(op, draft.ContinueKnife()))));
    if ((line || circular) && !op.path_.empty() && !draft.KnifeComplete() && !draft.FixKnifeStart()) {
        const auto fields = circular ? CircleFields(op) : CircularFields{"@cadStrokeLength", "@cadAngle"};
        const auto& input = draft.stroke_;
        for (int i : {0, 1}) {
            const auto caption = i ? fields.angle_ : fields.distance_;
            if (!caption) continue;
            std::string value = input.values_[i];
            if (input.field_ == i) {
                value += "│";
            }
            if (value.empty()) {
                value = "—";
            }
            value += i ? " °" : " mm";
            auto field = Button(
                             value,
                             Bind(send, C::SURFACE_STROKE_FIELD, i),
                             "",
                             input.field_ == i ? (input.Valid() ? kBlue : "#aa3936") : kField)
                             .Id(i ? "cad-line-angle" : "cad-line-length")
                             .Height(26)
                             .Width("58%")
                             .Attr(
                                 "box-shadow",
                                 Tone(
                                     "inset 0 1px 0 #2affffff, inset 0 -1px 0 #27000000",
                                     "inset 0 1px 0 #ffffffff, inset 0 -1px 0 #13263753"));
            rows.Children(PropertyCell(caption, std::move(field)));
        }
    } else if (!line && edit.selected_ < op.path_.size()) {
        auto p = op.StrokePoint(edit.selected_);
        rows.Children(
            Scalar("U", "cad-point-u", "mm", p.x, C::SURFACE_U, send),
            Scalar("V", "cad-point-v", "mm", p.y, C::SURFACE_V, send));
        if (!draft.PlanarStroke()) {
            rows.Children(Scalar("W", "cad-point-w", "mm", p.z, C::SURFACE_W, send));
        }
    }
    if (draft.stroke_.axis_ >= 0) {
        rows.Children(
            Label(std::string(1, char('X' + draft.stroke_.axis_)), kBodySize, kBlue, "center")
                .Background(kField)
                .Radius(4));
    }
    if (circular) {
        if (CanFlipArc(op.tool_)) {
            rows.Children(ToggleCell("@cadFlipArc", op.flip_arc_, Bind(send, C::SURFACE_ARC_FLIP),
                                     "edit-flip", true, "cad-flip-arc"));
        }
        if (CanTiltCircle(op.tool_)) {
            rows.Children(ToggleCell("@cadTiltCircle", op.tilt_circle_, Bind(send, C::SURFACE_VERTICAL),
                                     "cad-plane", true, "cad-tilt-circle"));
        }
        rows.Children(Hint(CirclePrompt(op.tool_, op.path_.size())));
        return rows;
    }
    if (!op.plane_ && op.depths_.empty()) {
        rows.Children(ToggleCell(
            "@cadKnife", op.knife_, Bind(send, C::SURFACE_KNIFE), "cad-trim", true, "cad-knife"));
    }
    if (draft.FixKnifeStart()) {
        rows.Children(Hint("@cadKnifeStart", true).Id("cad-knife-start"));
    } else if (op.knife_ && op.spline_ == SplineMode::CONTROL) {
        rows.Children(Hint("@cadKnifeControl").Id("cad-knife-control"));
    } else {
        rows.Children(Hint(op.knife_ ? "@cadKnifeHelp" : line ? "@cadLineHelp" : "@cadSplineHelp"));
    }
    return rows;
}

Node BridgeControls(const SurfaceDraft& draft, const Dispatch& send) {
    auto        stack   = Build::Column().Gap(6);
    const auto& spec    = *draft.op_.bridge_;
    auto        sources = Row(4);
    auto        params  = Row(4);
    auto        tension = Row(4);
    auto        sense   = Row(4);
    auto        compact = [](auto& row, const char* caption) {
        row.Children(
            Label(caption, kCaptionSize, kMuted).Width("33%").Attr("text-overflow", "ellipsis"));
    };
    compact(sources, "@cadCurve");
    compact(params, "@cadParameter");
    compact(tension, "@cadTension");
    compact(sense, "@cadSense");
    for (unsigned i : {0, 1}) {
        const auto& end    = spec.ends_[i];
        auto        letter = std::string(i ? "B" : "A");
        auto        text   = letter;
        if (i < draft.op_.ids_.size()) {
            text += " · " + std::to_string(draft.op_.ids_[i] + 1);
        }
        sources.Children(Button(
                             text,
                             Bind(send, C::SURFACE_REPICK, i),
                             "cad-pick-point",
                             draft.pending_ && draft.bridge_slot_ == i ? kBlue : kField)
                             .Height(26)
                             .IconSize(13)
                             .Grow(1)
                             .Attr("flex-basis", 0)
                             .Id("cad-repick-" + letter)
                             .Enabled(i <= draft.op_.ids_.size()));
        params.Children(ScalarField(
                            "@cadParameter",
                            i ? "cad-param-b" : "cad-param-a",
                            "",
                            end.parameter_,
                            i ? C::SURFACE_BRIDGE_B : C::SURFACE_BRIDGE_A,
                            send)
                            .Grow(1)
                            .Attr("flex-basis", 0));
        tension.Children(ScalarField(
                             "@cadTension",
                             i ? "cad-tension-b" : "cad-tension-a",
                             "",
                             end.tension_,
                             i ? C::SURFACE_TENSION_B : C::SURFACE_TENSION_A,
                             send)
                             .Grow(1)
                             .Attr("flex-basis", 0)
                             .Opacity(end.order_ ? 1.f : .45f)
                             .Enabled(end.order_ != 0));
        sense.Children(Button(end.forward_ ? "→" : "←", Bind(send, C::SURFACE_SENSE, i), "", kField)
                           .Height(25)
                           .Id("cad-sense-" + letter)
                           .Grow(1)
                           .Attr("flex-basis", 0));
    }
    stack.Children(
        std::move(sources), std::move(params), std::move(sense), std::move(tension), SectionRule());
    for (int i : {0, 1}) {
        auto order = Row(2).Padding(2).Radius(6).Background(kField).Grow(1);
        for (int g = 0; g < 4; ++g) {
            order.Children(Button(
                               "G" + std::to_string(g),
                               Bind(send, C::SURFACE_CONTINUITY, 4 * i + g),
                               "",
                               spec.ends_[i].order_ == g ? kBlue : "transparent")
                               .Id(std::format("cad-order-{}-{}", i, g))
                               .Height(24)
                               .PaddingHorizontal(1)
                               .Grow(1)
                               .Attr("flex-basis", 0));
        }
        stack.Children(Row(5).Children(
            Label(i ? "@cadBridgeEnd" : "@cadBridgeStart", kCaptionSize, kMuted)
                .Width("28%")
                .Attr("text-overflow", "ellipsis"),
            std::move(order)));
    }
    stack.Children(
        ToggleCell("@cadTrim", spec.trim_, Bind(send, C::SURFACE_TRIM), "", true, "cad-trim"),
        ToggleCell("@cadComb", draft.comb_, Bind(send, C::SURFACE_COMB), "", true, "cad-comb"));
    if (draft.pending_) {
        stack.Children(Hint(draft.bridge_slot_ ? "@cadPickB" : "@cadPickA"));
    }
    return stack;
}

Node PieceList(const SurfaceModel& model, const SurfaceDraft& draft, const Dispatch& send) {
    const auto& op    = draft.op_;
    auto        rows  = Build::Column().Gap(3);
    const int   count = int(model.pieces_.size());
    const int   page  = std::min(draft.page_, (count - 1) / SurfaceDraft::kPageSize);
    const int   start = page * SurfaceDraft::kPageSize;
    const int   stop  = std::min(count, start + SurfaceDraft::kPageSize);
    for (int i = start; i < stop; ++i) {
        auto kind       = model.pieces_[i].kind_;
        bool solid      = kind == SurfaceKind::SOLID;
        auto selectedId = std::ranges::find(op.ids_, uint32_t(i));
        bool selected   = op.domain_ == D::BODY && selectedId != op.ids_.end();
        bool isTool = selected && draft.InBoolean() && selectedId - op.ids_.begin() >= op.targets_;
        const auto type = solid                        ? "@cadBody"
                          : kind == SurfaceKind::PATCH ? "@cadPatch"
                                                       : "@cadDisk";
        auto       row  = Row(4).Height(27);
        row.Children(Button(
                         Translate(type) + "  " + std::to_string(i + 1),
                         Bind(send, C::SURFACE_PIECE, i),
                         solid                        ? "cube"
                         : kind == SurfaceKind::PATCH ? "cad-patch"
                                                      : "edit-circle",
                         isTool                          ? Tone("#653735", "#faddd9")
                         : selected && draft.InBoolean() ? Tone("#294466", "#dceaff")
                         : selected                      ? kBlue
                                                         : kField)
                         .Enabled(
                             !draft.Hidden(i) &&
                             (!draft.InBoolean() || (solid && !draft.accept_ && !draft.motion_)))
                         .Id("cad-part-" + std::to_string(i))
                         .Height(27)
                         .IconSize(15)
                         .Grow(1));
        if (selected && draft.InBoolean()) {
            row.Children(
                Build::Column().Width(7).Height(7).Radius(4).Background(
                    isTool ? "#ec6154" : "#518fff"),
                Label(isTool ? "@cadOperand" : "@cadTarget", kCaptionSize, kMuted)
                    .Attr("text-overflow", "ellipsis")
                    .Attr("flex-shrink", 1));
        }
        if (draft.ShortcutNumbers() && !draft.InBoolean()) {
            row.Children(Glyph(
                             draft.Hidden(i) ? "eye-off" : "eye",
                             draft.Hidden(i) ? "@show" : "@sceneHide",
                             Bind(send, C::SURFACE_SHOW_PIECE, i))
                             .Id("cad-eye-" + std::to_string(i))
                             .Width(27)
                             .Height(27));
        }
        if (!draft.Hidden(i) && solid && !selected && !draft.accept_ && op.domain_ == D::BODY &&
            model.pieces_[op.piece_].kind_ == SurfaceKind::SOLID) {
            row.Children(Glyph("plus", "@cadOperand", Bind(send, C::SURFACE_PLUS, i))
                             .Id("cad-operand-" + std::to_string(i))
                             .Width(27)
                             .Height(27));
        }
        rows.Children(std::move(row));
    }
    auto nav = Row(2);
    if (count > SurfaceDraft::kPageSize) {
        nav.Children(
            Glyph("chevron-left", "@previousTools", Bind(send, C::SURFACE_PAGE, page - 1))
                .Enabled(page > 0)
                .Width(23)
                .Height(23),
            Label(std::format("{}–{} / {}", start + 1, stop, count), kCaptionSize, kMuted),
            Glyph("chevron-right", "@nextTools", Bind(send, C::SURFACE_PAGE, page + 1))
                .Enabled(stop < count)
                .Width(23)
                .Height(23));
    }
    return Section("@cadParts", "cube", std::move(rows), std::move(nav));
}

Node CutControls(const SurfaceDraft& draft, const SurfaceModel& model, const Dispatch& send) {
    const auto& op       = draft.op_;
    const auto& cut      = *op.cut_;
    const bool  curves   = draft.CuttingCurves();
    auto        controls = Build::Column().Gap(6);
    auto        modes    = Row(3).Padding(2).Radius(6).Background(kField);
    for (int i : {0, 1}) {
        modes.Children(Button(
                           i ? "@cadCutCurves" : "@cadCutBodies",
                           Bind(send, C::SURFACE_CUT_KIND, i),
                           "",
                           curves == bool(i) ? kBlue : "transparent")
                           .Id(i ? "cad-cut-curves" : "cad-cut-bodies")
                           .Height(26)
                           .PaddingHorizontal(3)
                           .Enabled(!draft.accept_)
                           .Grow(1)
                           .Attr("flex-basis", 0));
    }
    controls.Children(std::move(modes));
    for (int i : {0, 1}) {
        const bool active = draft.picking_tools_ == bool(i);
        const auto role   = i ? "@cadCutters" : curves ? "@cadTargetCurves" : "@cadPickTargets";
        const auto count  = i ? cut.tools_.size() : op.ids_.size();
        controls.Children(
            Row(7)
                .Height(34)
                .Radius(6)
                .PaddingHorizontal(9)
                .Background(active ? Tone("#303e59", "#dceaff") : kField)
                .Children(
                    Build::Column().Width(8).Height(8).Radius(4).Background(
                        i ? "#ec6154" : "#518fff"),
                    Label(role).Grow(1).Attr("flex-basis", 0).Attr("text-overflow", "ellipsis"),
                    Label(std::to_string(count), kCaptionSize, count ? kText : kMuted),
                    Icon(
                        active  ? "pointer"
                        : count ? "check"
                                : "plus",
                        14),
                    ActionLayer(Translate(role), Bind(send, C::SURFACE_CUT_ROLE, i))
                        .Enabled(!draft.accept_)
                        .Id(i ? "cad-cut-tools" : "cad-cut-targets")));
    }
    controls.Children(
        ToggleCell(
            "@cadCutExtend",
            cut.extend_,
            Bind(send, C::SURFACE_CUT_EXTEND),
            "",
            !draft.accept_,
            "cad-cut-extend"),
        ToggleCell(
            "@cadCutScreen",
            cut.direction_.has_value(),
            Bind(send, C::SURFACE_CUT_SCREEN),
            "",
            !draft.accept_,
            "cad-cut-screen"));
    if (draft.CanCutByAxis(model)) {
        auto axes = Row(4).Height(26).Children(Label("@cadCutAxis", kCaptionSize, kMuted), Space());
        for (int i = 0; i < 3; ++i) {
            axes.Children(
                Button(std::string(1, "XYZ"[i]), Bind(send, C::SURFACE_AXIS, i), "", kField)
                    .Id("cad-cut-axis-" + std::to_string(i))
                    .Height(26)
                    .Width(34)
                    .PaddingHorizontal(3));
        }
        controls.Children(SectionRule(), std::move(axes));
    }
    return controls;
}

const char* FailureHint(const SurfaceDraft& draft, const SurfaceModel& model) {
    if (draft.op_.rebuild_) {
        const auto& spec = *draft.op_.rebuild_;
        if (!spec.Valid()) return "@cadRebuildRange";
        return spec.method_ == RebuildMethod::REFIT ? "@cadRefitRetry" : "@cadRebuildRetry";
    }
    if (draft.op_.tool_ == T::OFFSET_CURVE) return "@cadOffsetRetry";
    const auto& op = draft.op_;
    if (op.knife_) {
        return "@cadKnifeRetry";
    }
    if (op.cut_) {
        if (draft.CuttingCurves()) return "@cadCutCurveMiss";
        return op.cut_->extend_ ? "@cadCutRetry" : "@cadCutShort";
    }
    if (op.tool_ == T::SLICE) {
        if (op.piece_ < model.pieces_.size() && op.axis_ >= 0 && op.axis_ < 3 &&
            std::abs(op.amount_) >= model.pieces_[op.piece_].reach_[op.axis_]) {
            return "@cadSliceMiss";
        }
        return "@cadSliceRetry";
    }
    if (IsBlend(op.tool_) || op.tool_ == T::VARIABLE) {
        if (op.tool_ == T::ANGLED && !(op.secondary_ > 0. && op.secondary_ < 90.)) {
            return "@cadAngleLimit";
        }
        if (op.tool_ != T::ROUND && op.tool_ != T::CHAMFER &&
            (op.amount_ <= 0. || (op.Paired() && op.secondary_ <= 0.))) {
            return "@cadPositive";
        }
        if (op.piece_ < model.pieces_.size()) {
            const auto& joins = model.pieces_[op.piece_].tangent_joins_;
            if (std::ranges::any_of(
                    op.ids_, [&](auto id) { return std::ranges::binary_search(joins, id); })) {
                return "@cadSmoothJoin";
            }
        }
        if (op.tool_ == T::CONIC) {
            return "@cadConicRetry";
        }
        if (op.tool_ == T::VARIABLE) {
            return "@cadRejected";
        }
        return draft.tangent_ ? "@cadBlendRetry" : "@cadEnableChain";
    }
    if (op.TwoSided() && op.amount_ == -op.secondary_) {
        return "@cadCoincidentEnds";
    }
    if (op.extrude_wall_) return "@cadWallRetry";
    if (op.extrude_draft_) return "@cadDraftRetry";
    if (op.FaceExtrude() && op.ids_.size() > 1 && !draft.extrusion_.individual_ &&
        !FaceSweepAxis(model, op, false)) return "@cadIndividualHint";
    if (op.FaceExtrude() && !draft.extrusion_.Combining()) {
        return "@cadFaceExtrudeRetry";
    }
    if (op.Boolean() || draft.extrusion_.Combining()) {
        return "@cadBooleanRetry";
    }
    if (CircularTool(op.tool_)) {
        return "@cadNoArc";
    }
    return "@cadRejected";
}

Node Actions(const SurfaceDraft& draft, const Dispatch& send) {
    return Row(6).Children(
        Button("@cancel", Bind(send, C::SURFACE_CANCEL), "close", kField)
            .Id("surface-cancel")
            .Height(30)
            .Grow(1)
            .Attr("flex-basis", 0),
        Button(
            draft.accept_ ? "@evaluating" : "@applyMesh",
            Bind(send, C::SURFACE_ACCEPT),
            "check",
            kBlue)
            .Id("surface-apply")
            .Height(30)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Enabled(
                !draft.accept_ && !draft.PickingExtrusion() && ((!draft.rejected_ && (draft.running_ || draft.candidate_)) ||
                                   (draft.motion_ && draft.moved_))));
}

constexpr std::array
    planeNames{"@cadAutoOp", "XY", "YZ", "XZ", "@cadSelectedPlane", "@cadCameraPlane"};

bool CanChangePlane(const SurfaceDraft& draft) {
    return !draft.accept_ && (!draft.Active() || (draft.Drawing() && draft.op_.path_.empty()));
}

Node InspectorSection(
    const SurfaceDraft& draft,
    const Dispatch&     send,
    SurfaceSection      section,
    Key                 title,
    Key                 icon,
    Node&&              content,
    std::optional<Node> accessory = {}) {
    const bool folded = draft.view_.folded_[size_t(section)];
    auto       header = Row(5)
                      .Height(kSectionHeight)
                      .Children(
                          SectionHeader(title, icon),
                          std::move(accessory),
                          Glyph(
                              folded ? "chevron-right" : "chevron-down",
                              folded ? "@expandSection" : "@collapseSection",
                              Bind(send, C::SURFACE_FOLD, int(section)))
                              .Id("cad-fold-" + std::to_string(int(section)))
                              .Width(25)
                              .Height(25)
                              .IconSize(14));
    auto panel = SectionSurface().Children(std::move(header));
    if (!folded) {
        panel.Children(
            SectionRule(),
            Build::Column()
                .Attr("padding-top", 6)
                .Attr("padding-bottom", 10)
                .Children(std::move(content)));
    }
    return panel;
}

Node PlaneControls(const SurfaceModel& model, const SurfaceDraft& draft, const Dispatch& send) {
    auto       grid    = Row(2).Padding(2).Radius(7).Background(Tone("#18181b", "#eef0f3"));
    const bool enabled = CanChangePlane(draft);
    for (int i = 1; i <= 3; ++i) {
        grid.Children(Button(
                          planeNames[i],
                          Bind(send, C::SURFACE_PLANE, i),
                          "cad-plane",
                          int(draft.work_.source_) == i ? kBlue : "transparent")
                          .Height(27)
                          .IconSize(14)
                          .Grow(1)
                          .PaddingHorizontal(2)
                          .Attr("flex-basis", 0)
                          .Enabled(enabled)
                          .Id("cad-plane-" + std::to_string(i)));
    }
    auto content = Build::Column().Gap(5).Children(
        ToggleCell(
            "@cadSnap2D",
            draft.planar_,
            Bind(send, C::SURFACE_PLANAR),
            "cad-plane",
            !draft.accept_,
            "cad-snap-2d")
            .Id("cad-planar"),
        std::move(grid));
    for (auto mode : {PlaneSource::SELECTION, PlaneSource::CAMERA}) {
        bool camera = mode == PlaneSource::CAMERA;
        content.Children(
            Button(
                camera ? "@cadFromCamera" : "@cadFromSelection",
                Bind(send, C::SURFACE_PLANE, int(mode)),
                camera ? "camera" : "cad-pick-face",
                draft.work_.source_ == mode ? kBlue : kField)
                .Id(camera ? "cad-plane-camera" : "cad-plane-selection")
                .Height(27)
                .IconSize(15)
                .Enabled(enabled && (camera || SelectionPlane(model, draft.op_).has_value())));
    }
    if (draft.work_.Locked()) {
        if (enabled) {
            content.Children(Scalar(
                "@cadPlaneOffset",
                "cad-plane-offset",
                "mm",
                draft.work_.offset_,
                C::SURFACE_PLANE_OFFSET,
                send));
        }
        content.Children(Row(6).Children(
            Button("@cadNormal", Bind(send, C::SURFACE_NORMAL), "focus", kField).Height(27).Grow(1),
            Label("N", kCaptionSize, kMuted, "center").Width(22)));
    }
    return InspectorSection(
        draft,
        send,
        SurfaceSection::PLANE,
        "@cadPlanes",
        "cad-plane",
        std::move(content),
        draft.work_.Locked()
            ? Glyph("close", "@cadAutoOp", Bind(send, C::SURFACE_PLANE)).Enabled(enabled)
            : Label("@cadAutoOp", kCaptionSize, kMuted));
}

Node Properties(
    Slots&                slots,
    const State&          state,
    const Dispatch&       send,
    const std::vector<T>& tools) {
    const auto& draft = state.surface_;
    const auto& op    = draft.op_;
    const auto& model = *state.objects_[state.active_].version_->surface_;
    auto        stack = Build::Column().Gap(kPanelGap);
    if (draft.finder_ || draft.more_) {
        auto found = SurfaceChoices(model, draft);
        auto list  = Build::Column().Gap(4);
        if (!draft.more_) {
            list.Children(
                Row(6).Background(kField).Radius(6).PaddingHorizontal(8).Height(30).Children(
                    Icon("search", 14),
                    Label(
                        draft.query_.empty() ? "@search" : draft.query_,
                        kBodySize,
                        draft.query_.empty() ? kMuted : kText)
                        .Grow(1)
                        .Attr("text-overflow", "ellipsis"),
                    Label("↑ ↓", kCaptionSize, kMuted)));
        }
        const int first =
            draft.more_ ? 0 : std::clamp(draft.cursor_ - 4, 0, std::max(0, int(found.size()) - 8));
        for (int i = first; i < int(found.size()) && (draft.more_ || i < first + 8); ++i) {
            const auto& entry = found[i];
            auto        row   = Row(5).Height(draft.more_ ? 24 : 30);
            row.Children(Button(
                             entry.title_,
                             Bind(send, C::SURFACE_CHOOSE, i),
                             entry.icon_,
                             !draft.more_ && i == draft.cursor_ ? kBlue : "transparent")
                             .Enabled(entry.enabled_)
                             .Id("cad-command-" + std::to_string(i))
                             .Attr("text-align", "left")
                             .Grow(1)
                             .Height(draft.more_ ? 24 : 30)
                             .IconSize(16));
            if (!entry.shortcut_.empty()) {
                row.Children(Label(entry.shortcut_, kCaptionSize, kMuted, "center")
                                 .Radius(4)
                                 .Background(kField)
                                 .PaddingHorizontal(6)
                                 .Height(19));
            }
            list.Children(std::move(row));
        }
        if (found.empty()) {
            list.Children(Hint("@cadNoMatch"));
        }
        slots.overlay_ = Section(
            draft.more_ ? "@cadSuggested" : "@cadCommands",
            draft.more_ ? "cad-more" : "search",
            std::move(list),
            Glyph("close", "@cancel", Bind(send, draft.more_ ? C::SURFACE_MORE : C::SURFACE_FIND)));
    }
    if (draft.InsertingKnot() && !slots.overlay_) {
        auto content = Build::Column().Gap(8).Children(
            Scalar("@position", "cad-knot-position", "%", draft.knot_percent_, C::SURFACE_AMOUNT, send, draft.accept_),
            Hint(draft.rejected_ ? "@cadKnotRetry" : "@cadKnotHelp", draft.rejected_),
            Row(6).Children(
                Button("@cancel", Bind(send, C::SURFACE_CANCEL), "close", kField).Height(28).Grow(1),
                Button("@applyMesh", Bind(send, C::SURFACE_ACCEPT), "check", kBlue)
                    .Id("cad-knot-apply").Height(28).Grow(1).Enabled(!draft.accept_ && !draft.rejected_)));
        slots.overlay_ = Section("@cadInsertKnot", "cad-u", std::move(content));
    }
    if (draft.pending_ && !draft.InBoolean() && !op.bridge_ && !slots.overlay_) {
        auto t       = *draft.pending_;
        auto prompt  = CircularTool(t) ? CirclePrompt(t, 0)
                       : t == T::EXTRUDE     ? "@cadPickExtrusion"
                       : t >= T::BRIDGE    ? "@cadPickCurve"
                       : t >= T::RECTANGLE ? "@cadPlanePick"
                       : draft.Selected()  ? "@cadOperand"
                                           : "@cadTarget";
        auto content = Build::Column().Gap(6);
        if (t == T::RECTANGLE) content.Children(RectangleModes(draft, send));
        if (CircularTool(t)) content.Children(CircleTools(t, send, !model.curves_.empty()));
        if (t == T::LINE || t == T::SPLINE) {
            content.Children(ToggleCell(
                "@cadKnife",
                op.knife_,
                Bind(send, C::SURFACE_KNIFE),
                "cad-trim",
                true,
                "cad-knife"));
        }
        if (t == T::SPLINE) {
            content.Children(SplineModes(draft, send));
        }
        content.Children(
            Hint(op.knife_ ? "@cadKnifeHelp" : prompt),
            Button("@cancel", Bind(send, C::SURFACE_CANCEL), "close", kField).Height(28));
        slots.overlay_ = Section(
            t == T::UNION ? "@boolean" : titles[int(t)],
            t == T::UNION ? "cad-boolean" : icons[int(t)],
            std::move(content));
    }
    auto selection = Build::Column().Gap(5);
    int  domain    = int(draft.Selected() ? op.domain_ : draft.FilterName());
    if (op.TwoSided()) {
        const bool region = op.Region() || op.FaceExtrude();
        selection.Children(Row(7).Height(26).Children(
            Icon(region ? "cad-pick-face" : "cad-spline", 15),
            Label(op.FaceExtrude() ? "@face" : region ? "@cadRegion" : "@cadCurve"),
            Label(std::to_string(op.ids_.size()), kCaptionSize, kMuted),
            Space(),
            Label("E", kCaptionSize, kMuted)));
    } else if (op.CurveEdit() || draft.curve_ || !draft.curve_group_.empty() || draft.CuttingCurves()) {
        auto row = Row(7).Height(26).Children(Icon("cad-spline", 15), Label("@cadCurve"), Space());
        if (op.bridge_ && !draft.pending_) {
            row.Children(
                Label("Shift", kCaptionSize, kText, "center")
                    .Width(38)
                    .Radius(4)
                    .Background(kField),
                Label("@cadFine", kCaptionSize, kMuted));
        }
        selection.Children(std::move(row));
    } else {
        selection.Children(Row(7).Height(26).Children(
            Icon(op.plane_ ? "cad-plane" : symbols[domain], 15),
            Label(op.plane_ ? planeNames[int(draft.work_.source_)] : names[domain]),
            Space(),
            Label(op.plane_ ? "N" : "Shift", kCaptionSize, kText, "center")
                .Width(38)
                .Radius(4)
                .Background(kField),
            Label(op.plane_ ? "@cadNormal" : "@meshToggle", kCaptionSize, kMuted)
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis")));
    }
    if ((op.TwoSided() && !draft.engaged_) || draft.curve_) {
        selection.Children(ToolButton(T::EXTRUDE, draft, send, true).Height(28).Background(kField));
    }
    if (draft.curve_ || !draft.curve_group_.empty()) {
        selection.Children(Button("@cadRebuild", Bind(send, C::SURFACE_TOOL, int(T::REBUILD_CURVE)),
                                  "cad-rebuild", kField)
                               .Id("cad-rebuild").Height(26).Enabled(!draft.pending_ && !draft.accept_));
        selection.Children(Button("@cadOffsetCurve", Bind(send, C::SURFACE_TOOL, int(T::OFFSET_CURVE)),
                                  "cad-offset-curve", kField)
                               .Id("cad-offset-curve").Height(26).Enabled(!draft.pending_ && !draft.accept_));
    }
    if (draft.curve_) {
        const auto& curve = *draft.curve_;
        auto        info  = Row(6).Height(21).Children(
            Label(
                std::format(
                    "{} {}    {} {}",
                    Translate("@cadDegree"),
                    curve.degree_,
                    Translate("@cadSpans"),
                    curve.spans_),
                kCaptionSize,
                kMuted),
            Space());
        if (curve.length_) {
            info.Children(Label(std::format("{:.3f} mm", *curve.length_), kCaptionSize));
        }
        selection.Children(info.Id("cad-curve-info"));
        if (curve.clamped_) {
            selection.Children(Row(4).Children(
                Button("@cadInsertKnot", Bind(send, C::SURFACE_TOOL, int(T::INSERT_U)), "cad-u", kField)
                    .Id("cad-insert-knot").Height(26).Grow(1).Enabled(!draft.pending_ && !draft.accept_),
                Button("@cadRaiseDegree", Bind(send, C::SURFACE_TOOL, int(T::DEGREE_U)), "cad-degree-u", kField)
                    .Id("cad-raise-degree").Height(26).Grow(1)
                    .Enabled(curve.degree_ < 16 && !draft.pending_ && !draft.accept_)));
        }
        if (curve.can_unjoin_) {
            selection.Children(Button("@cadUnjoinCurve", Bind(send, C::SURFACE_TOOL, int(T::UNJOIN_CURVE)),
                                      "cad-segment", kField)
                                   .Id("cad-unjoin").Height(26).Enabled(!draft.pending_ && !draft.accept_));
        }
        selection.Children(Button("@cadReverseCurve", Bind(send, C::SURFACE_TOOL, int(T::REVERSE)),
                                  "rig-swap", kField)
                               .Id("cad-reverse-curve").Height(26).Enabled(!draft.pending_ && !draft.accept_));
        if (curve.radius_ && curve.sweep_) {
            auto size = curve.closed_ ? std::format("Ø {:.3f} mm", 2. * *curve.radius_)
                                      : std::format("R {:.3f} mm    {:.2f}°", *curve.radius_, *curve.sweep_);
            selection.Children(Label(size, kBodySize, kText).Id("cad-curve-radius"));
        }
        if (draft.rejected_) {
            selection.Children(Hint("@cadRejected", true));
        }
        if (draft.curve_point_) {
            const auto i = *draft.curve_point_;
            const auto p = curve.poles_.at(i) + model.origin_;
            selection.Children(
                Label(std::format("#{}  /  {}", i + 1, curve.poles_.size()), kCaptionSize, kMuted)
                    .Id("cad-pole-index"));
            for (int axis = 0; axis < 3; ++axis) {
                selection.Children(Row(6).Height(18).Children(
                    Label(std::string(1, "XYZ"[axis]), kCaptionSize, kMuted),
                    Space(),
                    Label(std::format("{:.3f} mm", p[axis]), kCaptionSize)));
            }
        } else if (!draft.Allows(D::POINT)) {
            selection.Children(Row(6).Height(22).Children(
                Label("1", kCaptionSize, kText, "center").Width(22).Radius(4).Background(kField),
                Label(names[int(D::POINT)], kCaptionSize, kMuted)));
        }
    } else if (!draft.curve_group_.empty()) {
        selection.Children(
            Button("@cadJoinCurves", Bind(send, C::SURFACE_TOOL, int(T::JOIN_CURVES)), "cad-bridge", kField)
                .Id("cad-join").Height(28).Enabled(!draft.pending_ && !draft.accept_),
            Hint(draft.rejected_ ? "@cadChainRetry" : "@cadChainHelp", draft.rejected_));
    } else if (draft.InCut()) {
        selection.Children(Hint(
            draft.picking_tools_    ? "@cadCutters"
            : draft.CuttingCurves() ? "@cadTargetCurves"
                                    : "@cadPickTargets"));
    } else if (draft.InBoolean() && draft.pending_) {
        selection.Children(Hint(draft.picking_tools_ ? "@cadPickTools" : "@cadPickTargets"));
    } else if (op.bridge_ && draft.pending_) {
        selection.Children(Hint(draft.bridge_slot_ ? "@cadPickB" : "@cadPickA"));
    } else if (!draft.Selected()) {
        selection.Children(Hint(
            op.CurveEdit()   ? "@cadPickCurve"
            : draft.pending_ ? "@cadPlanePick"
            : model.pieces_.empty() ? (model.Regions().empty() ? "@cadOpenDrawing" : "@cadClosedDrawing")
                             : "@cadPick"));
    } else if (op.piece_ < model.pieces_.size()) {
        const auto& piece = model.pieces_[op.piece_];
        if (op.domain_ == D::FACE && !piece.areas_.empty()) {
            double area = 0;
            for (auto id : op.ids_) {
                area += piece.areas_[id];
            }
            if (!draft.work_.Locked() && !draft.finder_ &&
                std::ranges::find(tools, T::RECTANGLE) != tools.end()) {
                selection.Children(Row(5).Height(27).Children(
                    Button("@cadNormal", Bind(send, C::SURFACE_NORMAL), "focus", kField)
                        .Id("cad-normal")
                        .Height(26)
                        .Grow(1),
                    Label("N", kCaptionSize, kMuted, "center").Width(22)));
            }
            if (area > 0) {
                selection.Children(Label(std::format("{:.3f} mm²", area), kCaptionSize, kMuted));
            }
        } else if (op.domain_ == D::EDGE && !op.CurveEdit()) {
            double length   = 0;
            bool   measured = true;
            for (auto id : op.ids_) {
                const auto& curve = piece.edges_.at(id);
                measured          = measured && curve.size() == 2;
                for (size_t i = 1; i < curve.size(); ++i) {
                    length += glm::distance(curve[i - 1], curve[i]);
                }
            }
            if (length > 0.) {
                selection.Children(Label(
                    std::format("{}{:.3f} mm", measured ? "" : "≈ ", length),
                    kCaptionSize,
                    kMuted));
            }
        } else if (op.domain_ == D::POINT && op.ids_.size() == 2) {
            selection.Children(Label(
                std::format(
                    "{:.3f} mm",
                    glm::distance(piece.points_.at(op.ids_[0]), piece.points_.at(op.ids_[1]))),
                kCaptionSize,
                kMuted));
        } else if (op.domain_ == D::BODY && op.ids_.size() == 2) {
            selection.Children(Row(4).Children(
                Label(Translate("@cadTarget") + " " + std::to_string(op.ids_[0] + 1)),
                Space(),
                Glyph("rig-swap", "@cadSwap", Bind(send, C::SURFACE_SWAP))
                    .Id("cad-swap")
                    .Enabled(!draft.accept_ && !draft.motion_),
                Space(),
                Label(Translate("@cadOperand") + " " + std::to_string(op.ids_[1] + 1))));
        } else if (op.domain_ == D::BODY && piece.volume_ > 0 && op.ids_.size() == 1) {
            selection.Children(
                Label(std::format("{:.3f} mm³", piece.volume_), kCaptionSize, kMuted));
        }
    }
    stack.Children(Section(
        "@meshSelection",
        "cad-auto",
        std::move(selection),
        Label(
            op.plane_ ? std::string("UV") : std::to_string(draft.curve_ ? 1 : !draft.curve_group_.empty() ? draft.curve_group_.size() : op.ids_.size()),
            kCaptionSize,
            (draft.Selected() || draft.curve_ || !draft.curve_group_.empty()) ? Tone("#ffcb81", "#9a4705") : kMuted,
            "center")
            .Height(19)
            .Attr("min-width", 22)
            .PaddingHorizontal(6)
            .Radius(5)
            .Background((draft.Selected() || draft.curve_ || !draft.curve_group_.empty()) ? Tone("#473727", "#fff0df") : kField)));
    if (!op.profile_) {
        stack.Children(PlaneControls(model, draft, send));
    }
    if ((model.pieces_.size() > 1 || !draft.hidden_.empty()) &&
        (!draft.Active() || draft.InBoolean()) && (!draft.Selected() || op.domain_ == D::BODY)) {
        stack.Children(PieceList(model, draft, send));
    }
    if (!tools.empty() && !draft.Selected() && !op.bridge_ && !draft.InBoolean() && !draft.InCut()) {
        auto create = Build::Column().Gap(4);
        for (size_t i = 0; i < tools.size(); i += 2) {
            auto row = Row(4);
            for (size_t j = i; j < std::min(i + 2, tools.size()); ++j) {
                row.Children(ToolButton(tools[j], draft, send, true)
                                 .Grow(1)
                                 .Attr("flex-basis", 0)
                                 .Height(30)
                                 .PaddingHorizontal(3)
                                 .Background(kField));
            }
            create.Children(std::move(row));
        }
        stack.Children(
            InspectorSection(draft, send, SurfaceSection::ADD, "@add", "plus", std::move(create)));
    }
    if ((draft.Selected() || op.bridge_ || draft.InBoolean() || draft.InCut()) && !slots.overlay_) {
        auto params = Build::Column().Gap(op.SolidExtrude() ? 4 : 7);
        if (op.rebuild_) {
            const auto& spec = *op.rebuild_;
            constexpr std::array names{"@cadRefit", "@cadFitPoints", "@cadFitExplicit"};
            auto methods = Row(3).Padding(2).Radius(6).Background(kField);
            for (int i = 0; i < int(names.size()); ++i) {
                methods.Children(Button(names[i], Bind(send, C::SURFACE_REBUILD_MODE, i), "",
                                        i == int(spec.method_) ? kBlue : kField)
                    .Id("cad-fit-mode-" + std::to_string(i)).Height(26).PaddingHorizontal(2)
                    .Grow(1).Attr("flex-basis", 0).Enabled(!draft.accept_));
            }
            params.Children(std::move(methods));
            if (spec.method_ == RebuildMethod::REFIT) {
                params.Children(
                    Scalar("@cadTolerance", "cad-fit-tolerance", "mm", spec.tolerance_,
                           C::SURFACE_REBUILD_TOLERANCE, send, draft.accept_),
                    ToggleCell("@cadFitCorners", spec.corners_, Bind(send, C::SURFACE_REBUILD_CORNERS),
                               "", !draft.accept_, "cad-fit-corners"));
            } else if (spec.method_ == RebuildMethod::POINTS) {
                params.Children(Scalar("@cadControlPoint", "cad-fit-count", "", spec.points_,
                                       C::SURFACE_REBUILD_COUNT, send, draft.accept_));
            } else {
                params.Children(
                    Scalar("@cadDegree", "cad-fit-degree", "", spec.degree_, C::SURFACE_REBUILD_DEGREE, send, draft.accept_),
                    Scalar("@cadSpans", "cad-fit-spans", "", spec.spans_, C::SURFACE_REBUILD_SPANS, send, draft.accept_),
                    Scalar("@cadWeight", "cad-fit-weight", "", spec.weight_, C::SURFACE_REBUILD_WEIGHT, send, draft.accept_));
            }
            if (auto report = draft.candidate_ ? RebuildPreview(*draft.candidate_->surface_) : nullptr) {
                params.Children(SectionRule(), Row(4).Height(21).Children(
                    Label(spec.method_ == RebuildMethod::REFIT ? "@cadFitBound" : "@cadFitSampled", kCaptionSize, kMuted),
                    Space(), Label(RebuildErrorText(report->deviation_), kCaptionSize).Id("cad-fit-error")));
            } else if (draft.running_) {
                params.Children(Hint("@evaluating"));
            }
        } else if (draft.InCut()) {
            params.Children(CutControls(draft, model, send));
        } else if (op.TwoSided()) {
            const bool region = op.Region() || op.FaceExtrude();
            params.Children(
                Row(7).Height(30).PaddingHorizontal(8).Radius(6).Background(kField).Children(
                    Icon(region ? "cad-pick-face" : "cad-spline", 15),
                    Label(op.FaceExtrude() ? "@face" : region ? "@cadRegion" : "@cadCurve"),
                    Label(std::to_string(op.ids_.size()), kCaptionSize, kText)
                        .Id("cad-extrude-count"),
                    Space(),
                    Label(region ? "@cadBody" : "@cadPatch", kCaptionSize, kMuted)));
            auto pick = [&](ExtrudePick mode, const char* label, const char* id) {
                return Button(label, Bind(send, C::SURFACE_EXTRUDE_PICK, int(mode)), "",
                              draft.extrude_pick_ == mode ? kBlue : kField)
                    .Id(id).Height(26).Grow(1).Attr("flex-basis", 0)
                    .Enabled(!draft.accept_ && !draft.picking_extrude_targets_);
            };
            params.Children(Row(4).Children(
                pick(ExtrudePick::FREE, "@cadExtrudeFree", "cad-extrude-free"),
                pick(ExtrudePick::PIVOT, "@cadExtrudePivot", "cad-extrude-pivot"),
                pick(ExtrudePick::RESET, "@cadExtrudeNormal", "cad-extrude-normal")));
            if (draft.PickingExtrusion()) {
                params.Children(Hint(draft.extrude_bad_pick_ ? "@cadExtrudeInvalid"
                                     : draft.extrude_pick_ == ExtrudePick::PIVOT ? "@cadPickPivot"
                                     : draft.extrude_start_ ? "@cadPickEnd" : "@cadPickStart",
                                     draft.extrude_bad_pick_).Id("cad-extrude-prompt"));
            } else if (op.extrude_axis_) {
                const auto& axis = *op.extrude_axis_;
                params.Children(Label(std::format("X {:.3f}   Y {:.3f}   Z {:.3f}", axis.x, axis.y, axis.z),
                                      kCaptionSize, kMuted, "center").Id("cad-extrude-axis"));
            }
            if (op.SolidExtrude() && !model.pieces_.empty()) {
                const auto&          ext   = draft.extrusion_;
                const bool           any   = !draft.ExtrudeTargets(model).empty();
                auto                 modes = Row(3).Padding(2).Radius(6).Background(kField);
                if (op.FaceExtrude() && op.ids_.size() == 1) {
                    modes.Children(Button("@cadAutoOp", Bind(send, C::SURFACE_MODE, RegionExtrusion::kAutomatic),
                                          "", ext.automatic_ ? kBlue : kField)
                                       .Id("cad-extrude-auto").Height(27).PaddingHorizontal(5)
                                       .Enabled(!draft.accept_ && any));
                }
                constexpr std::array labels{
                    "@cadSeparate", "@cadUnion", "@cadCut", "@cadIntersect", "@cadSlice"};
                constexpr std::array marks{
                    "cube", "cad-union", "cad-cut", "cad-intersect", "cad-slice"};
                for (int i = 0; i < int(labels.size()); ++i) {
                    modes.Children(Glyph(
                                       marks[i],
                                       labels[i],
                                       Bind(send, C::SURFACE_MODE, i),
                                       int(ext.mode_) == i)
                                       .Id("cad-extrude-mode-" + std::to_string(i))
                                       .Enabled(!draft.accept_ && (!i || any))
                                       .Height(27)
                                       .Grow(1)
                                       .Attr("flex-basis", 0));
                }
                params.Children(std::move(modes));
                if (op.FaceExtrude() && op.ids_.size() > 1) {
                    params.Children(ToggleCell("@cadIndividual", ext.individual_,
                        Bind(send, C::SURFACE_INDIVIDUAL), "cad-pick-face",
                        !draft.accept_ && !draft.dragging_, "cad-individual"));
                    if (!draft.rejected_ && !ext.individual_ && !FaceSweepAxis(model, op, false))
                        params.Children(Hint("@cadIndividualHint").Id("cad-individual-hint"));
                }
                if (ext.Combining()) {
                    params.Children(
                        Button(
                            Translate("@cadTarget") + "  " + std::to_string(ext.targets_.size()),
                            Bind(send, C::SURFACE_BOOL_ROLE),
                            draft.picking_extrude_targets_ ? "pointer" : "cad-pick-body",
                            draft.picking_extrude_targets_ ? kBlue : kField)
                            .Id("cad-extrude-targets")
                            .Enabled(!draft.accept_)
                            .Height(28),
                        ToggleCell(
                            "@cadKeep",
                            ext.keep_,
                            Bind(send, C::SURFACE_KEEP),
                            "copy",
                            !draft.accept_,
                            "cad-extrude-keep"));
                }
            }
        } else if (UsesAxis(op.tool_)) {
            auto axes =
                Row(1).Width("58%").Padding(2).Radius(7).Background(Tone("#18181b", "#eef0f3"));
            for (int i = 0; i < 3; ++i) {
                axes.Children(
                    AxisButton(
                        i, Bind(send, C::SURFACE_AXIS, i), op.axis_ == i ? kBlue : "transparent")
                        .Height(25)
                        .Grow(1)
                        .Attr("flex-basis", 0)
                        .Radius(5)
                        .IconSize(14));
            }
            params.Children(PropertyCell("@localAxes", std::move(axes)));
        }
        if (op.bridge_) {
            params.Children(BridgeControls(draft, send));
        } else if (draft.PointStroke()) {
            params.Children(SplineControls(draft, send, !model.curves_.empty()));
        } else if (op.Stroke()) {
            params.Children(
                Hint(op.tool_ == T::SPIRAL ? "@cadCenterRim" : "@cadPath"),
                Row(5).Children(
                    Label("@point"),
                    Space(),
                    Label(std::to_string(op.path_.size())),
                    Glyph("chevron-left", "@cancel", Bind(send, C::SURFACE_UNPOINT))
                        .Enabled(!op.path_.empty())));
            if (op.tool_ == T::SPIRAL) {
                params.Children(
                    Scalar("@cadTurns", "cad-turns", "", op.amount_, C::SURFACE_AMOUNT, send));
            }
        } else if (draft.motion_) {
            const auto& motion = *draft.motion_;
            if (motion.kind_ != T::SCALE) {
                auto axes = Row(2).Padding(2).Radius(7).Background(kField);
                for (int i = 0; i < 3; ++i) {
                    axes.Children(AxisButton(
                                      i,
                                      Bind(send, C::SURFACE_AXIS, i),
                                      motion.axis_ == i ? kBlue : "transparent")
                                      .Height(26)
                                      .Radius(5)
                                      .Grow(1)
                                      .Attr("flex-basis", 0)
                                      .Id("cad-tool-axis-" + std::to_string(i)));
                }
                params.Children(std::move(axes));
            }
            params.Children(Scalar(
                titles[int(motion.kind_)],
                "cad-tool-amount",
                SurfaceUnit(motion.kind_),
                motion.value_,
                C::SURFACE_AMOUNT,
                send));
        } else if (op.Boolean()) {
            for (int i : {0, 1}) {
                const bool picking = draft.picking_tools_ == bool(i);
                auto       count   = i ? op.ids_.size() - op.targets_ : op.targets_;
                auto       role    = i ? "@cadPickTools" : "@cadPickTargets";
                params.Children(
                    Row(6)
                        .Height(34)
                        .Radius(6)
                        .PaddingHorizontal(9)
                        .Background(picking ? Tone("#303e59", "#dceaff") : kField)
                        .Children(
                            Build::Column().Width(8).Height(8).Radius(4).Background(
                                i ? "#ec6154" : "#518fff"),
                            Label(role)
                                .Grow(1)
                                .Attr("flex-basis", 0)
                                .Attr("text-overflow", "ellipsis"),
                            Label(std::to_string(count), kCaptionSize, count ? kText : kMuted),
                            Icon(
                                picking && draft.pending_ ? "pointer"
                                : count                   ? "check"
                                                          : "plus",
                                14),
                            ActionLayer(Translate(role), Bind(send, C::SURFACE_BOOL_ROLE, i))
                                .Enabled(!draft.accept_)
                                .Id(i ? "cad-bool-tools" : "cad-bool-targets")));
            }
            auto options = Row(3).Padding(2).Radius(6).Background(kField);
            for (int i = 0; i < 4; ++i) {
                const bool active = op.slice_ ? i == 3 : int(op.tool_) - int(T::UNION) == i;
                options.Children(Button(
                                     i == 3 ? "@cadSlice" : titles[int(T::UNION) + i],
                                     Bind(send, C::SURFACE_BOOL_MODE, i),
                                     "",
                                     active ? kBlue : "transparent")
                                     .Id("cad-bool-" + std::to_string(i))
                                     .Enabled(!draft.accept_)
                                     .Height(26)
                                     .Grow(1)
                                     .Attr("flex-basis", 0)
                                     .PaddingHorizontal(2));
            }
            params.Children(
                std::move(options),
                Row(6).Height(28).Children(
                    Glyph("rig-swap", "@cadSwap", Bind(send, C::SURFACE_SWAP))
                        .Id("cad-bool-swap")
                        .Enabled(!draft.accept_ && op.targets_ && op.targets_ < op.ids_.size())
                        .Width(28)
                        .Height(28),
                    Space(),
                    ToggleCell(
                        "@cadKeep",
                        op.keep_,
                        Bind(send, C::SURFACE_KEEP),
                        "copy",
                        !draft.accept_,
                        "cad-keep")
                        .Grow(1)));
        } else if (draft.Drawing()) {
            if (op.tool_ == T::HEXAGON) {
                params.Children(Row(4).Height(26).Children(
                    Label("@cadPolygon"),
                    Space(),
                    Glyph("chevron-left", "@cadPolygon", Bind(send, C::SURFACE_SIDES, -1)),
                    Label(std::to_string(op.sides_)),
                    Glyph("chevron-right", "@cadPolygon", Bind(send, C::SURFACE_SIDES, 1)),
                    Button(
                        "V", Bind(send, C::SURFACE_VERTICAL), "", draft.vertical_ ? kBlue : kField)
                        .Width(26),
                    Button(
                        "C",
                        Bind(send, C::SURFACE_CIRCUMSCRIBE),
                        "",
                        draft.circumscribed_ ? kBlue : kField)
                        .Width(26)));
            }
            const char* prompt = "@cadCenterRim";
            if (op.tool_ == T::RECTANGLE) {
                params.Children(RectangleModes(draft, send));
                prompt = draft.rectangle_ == RectangleMode::CENTER ? "@cadRectCenterHelp"
                       : draft.rectangle_ == RectangleMode::THREE_POINT ? "@cadRectThreeHelp"
                       : "@cadCorners";
            }
            params.Children(
                Hint(prompt),
                Button(
                    op.plane_ ? "@cadPlaneCenter" : "@cadCentered",
                    Bind(send, C::SURFACE_CENTER),
                    "cad-point",
                    kField)
                    .Height(28));
        } else if (op.profile_) {
            const auto&          p     = *op.profile_;
            auto                 modes = Row(2).Background(kField).Padding(2).Radius(6);
            constexpr std::array labels{"@cadAutoOp", "@cadThrough", "@cadSeparate", "@cadCurve"};
            const bool solid = op.piece_ < model.pieces_.size() &&
                               model.pieces_[op.piece_].kind_ == SurfaceKind::SOLID;
            for (auto mode : {ProfileMode::OUTLINE, ProfileMode::JOIN_CUT,
                              ProfileMode::THROUGH, ProfileMode::SEPARATE}) {
                if (!solid && mode < ProfileMode::SEPARATE) continue;
                modes.Children(Button(labels[int(mode)], Bind(send, C::SURFACE_MODE, int(mode)),
                                      "", mode == p.mode_ ? kBlue : "transparent")
                                   .Id("cad-profile-mode-" + std::to_string(int(mode)))
                                   .Enabled(!draft.accept_)
                                   .Height(25)
                                   .PaddingHorizontal(2)
                                   .Grow(1)
                                   .Attr("flex-basis", 0));
            }
            modes.Children(Glyph("edit-flip", "@cadRedraw", Bind(send, C::SURFACE_REDRAW))
                               .Id("cad-redraw")
                               .Width(26)
                               .Height(25)
                               .IconSize(14));
            params.Children(std::move(modes));
            if (!op.Through() && !op.Outline()) {
                params.Children(Dimension(draft, send));
            }
            params.Children(Scalar(
                op.tool_ == T::RECTANGLE ? "@width" : "@cadDiameter",
                "cad-width",
                "mm",
                p.width_,
                C::SURFACE_WIDTH,
                send));
            if (op.tool_ == T::RECTANGLE) {
                params.Children(
                    Scalar("@height", "cad-height", "mm", p.height_, C::SURFACE_HEIGHT, send));
            }
            if (op.tool_ != T::CIRCLE) {
                params.Children(
                    Scalar("@rotation", "cad-angle", "°", p.angle_, C::SURFACE_ANGLE, send));
            }
            params.Children(
                Scalar("@cadOffsetU", "cad-offset-u", "mm", p.u_, C::SURFACE_U, send),
                Scalar("@cadOffsetV", "cad-offset-v", "mm", p.v_, C::SURFACE_V, send));
        } else if (!draft.InCut() && !draft.Immediate()) {
            if (op.Array()) {
                params.Children(ToggleCell(
                    "@cadExtent",
                    op.extent_,
                    Bind(send, C::SURFACE_EXTENT),
                    "",
                    true,
                    "cad-extent"));
            }
            const auto linked = LinkedSetback(model, op);
            const bool pair = op.TwoSided() || op.tool_ == T::ASYMMETRIC ||
                              op.tool_ == T::CONIC || linked.has_value();
            if (pair) {
                auto distances = Row(4).Height(28);
                distances.Children(Dimension(draft, send, false, true));
                if (op.TwoSided()) {
                    distances.Children(Glyph(
                                           "link2",
                                           "@cadSymmetric",
                                           Bind(send, C::SURFACE_EXTENT),
                                           draft.symmetric_)
                                           .Width(26)
                                           .Height(28)
                                           .IconSize(16)
                                           .Id("cad-symmetric"));
                    distances.Children(Dimension(draft, send, true, true));
                } else if (linked && op.tool_ == T::ANGLED) {
                    distances.Children(
                        ScalarField("@cadSecond", "cad-setback", "mm", *linked,
                                    C::SURFACE_SECOND, [send](C command, int value) {
                                        if (command == C::SURFACE_SECOND) {
                                            send(C::SURFACE_SETBACK, std::abs(value));
                                        } else {
                                            send(command, value);
                                        }
                                    }, false, true, T::ASYMMETRIC)
                            .Grow(1)
                            .Attr("flex-basis", 0));
                } else if (linked) {
                    distances.Children(ScalarField(
                                           "@cadSecond",
                                           "cad-linked-distance",
                                           "mm",
                                           *linked,
                                           C::SURFACE_SECOND,
                                           send,
                                           true)
                                           .Grow(1)
                                           .Attr("flex-basis", 0));
                } else {
                    distances.Children(Dimension(draft, send, true, true));
                }
                if (!op.TwoSided()) {
                    const bool fillet = Current(op) == T::ROUND || op.tool_ == T::CONIC;
                    const bool equal  = fillet ? op.tool_ == T::ROUND : Current(op) == T::CHAMFER;
                    const auto next   = fillet ? (equal ? T::CONIC : T::ROUND)
                                               : (equal ? T::ASYMMETRIC : T::CHAMFER);
                    distances.Children(
                        Glyph(
                            "link2",
                            next == T::ASYMMETRIC || next == T::CONIC ? "@cadTwoSides"
                                                                      : "@cadEqualSides",
                            Bind(send, C::SURFACE_TOOL, int(next)),
                            equal)
                            .Width(26)
                            .Height(28)
                            .IconSize(16)
                            .Id(fillet ? "cad-fillet-link" : "cad-distance-link"));
                }
                params.Children(std::move(distances));
                if (op.SolidExtrude() && (op.Region() || op.ids_.size() == 1)) {
                    params.Children(Scalar("@cadDraft", "cad-extrude-draft", "°",
                                           op.extrude_draft_, C::SURFACE_ANGLE, send));
                    params.Children(Scalar("@cadWall", "cad-extrude-wall", "mm",
                                           op.extrude_wall_, C::SURFACE_WALL, send));
                }
            } else if (op.tool_ == T::OFFSET_CURVE) {
                params.Children(Row(5).Children(
                    Dimension(draft, send).Grow(1),
                    Glyph("rig-swap", "@cadFlipArc",
                          Bind(send, C::SURFACE_AMOUNT, -int(std::round(op.amount_ * 1000.))))
                        .Id("cad-offset-flip").Width(28).Height(28).Enabled(op.amount_ != 0. && !draft.accept_)));
            } else {
                params.Children(Dimension(draft, send));
            }
            if (op.Paired() && (!pair || op.tool_ == T::ANGLED)) {
                if (op.tool_ == T::ANGLED)
                    params.Children(Dimension(draft, send, true).Id("cad-angle-row"));
                else
                    params.Children(Dimension(draft, send, true));
                if (op.Array()) {
                    params.Children(
                        Scalar("@cadPitch", "cad-pitch", "mm", op.pitch_, C::SURFACE_PITCH, send),
                        Scalar("@cadRows", "cad-rows", "", op.rows_, C::SURFACE_ROWS, send));
                }
            }
        }
        if (IsBlend(op.tool_)) {
            auto choices = Row(2).Background(kField).Radius(6).Padding(2);
            for (auto t : {T::ROUND, T::G2, T::CHORD, T::CHAMFER}) {
                choices.Children(
                    Button(
                        t == T::ROUND   ? "G1"
                        : t == T::G2    ? "G2"
                        : t == T::CHORD ? "@cadChord"
                                        : "@bevel",
                        Bind(send, C::SURFACE_TOOL, int(t)),
                        "",
                        (Current(op) == t || (t == T::ROUND && op.tool_ == T::CONIC) ||
                         (t == T::CHAMFER && (op.tool_ == T::ANGLED || op.tool_ == T::ASYMMETRIC)))
                            ? kBlue
                            : "transparent")
                        .Height(25)
                        .PaddingHorizontal(3)
                        .Grow(1)
                        .Attr("flex-basis", 0));
            }
            params.Children(std::move(choices));
            if (Current(op) == T::CHAMFER || op.tool_ == T::ANGLED || op.tool_ == T::ASYMMETRIC) {
                auto mode = Row(3).Padding(2).Radius(6).Background(kField);
                for (auto t : {T::CHAMFER, T::ASYMMETRIC, T::ANGLED}) {
                    mode.Children(Button(
                                      t == T::CHAMFER      ? "@cadEqualSides"
                                      : t == T::ASYMMETRIC ? "@cadTwoSides"
                                                           : "@cadAngle",
                                      Bind(send, C::SURFACE_TOOL, int(t)),
                                      "",
                                      Current(op) == t ? kBlue : "transparent")
                                      .Id(t == T::CHAMFER      ? "cad-linked"
                                          : t == T::ASYMMETRIC ? "cad-unlinked"
                                                               : "cad-by-angle")
                                      .Height(26)
                                      .Grow(1)
                                      .Attr("flex-basis", 0)
                                      .PaddingHorizontal(2));
                }
                params.Children(std::move(mode));
            }
            auto chain = ToggleCell(
                "@cadChain", draft.tangent_, Bind(send, C::SURFACE_CHAIN), "edit-linked", true,
                "cad-tangent");
            if (op.tool_ == T::CONIC || op.tool_ == T::ASYMMETRIC) {
                params.Children(Row(6).Height(28).Children(
                    Glyph("rig-swap", "@cadSwapDistances", Bind(send, C::SURFACE_SWAP))
                        .Id("cad-swap-distances")
                        .Enabled(draft.CanSwapDistances())
                        .Width(28)
                        .Height(28),
                    chain.Grow(1)));
            } else {
                params.Children(std::move(chain));
            }
        } else if (op.tool_ == T::PUSH && std::ranges::find(tools, T::RECTANGLE) != tools.end()) {
            params.Children(Button(
                                draft.matching_ ? "@cadMatchPick" : "@cadMatch",
                                Bind(send, C::SURFACE_MATCH),
                                "snap",
                                draft.matching_ ? kBlue : kField)
                                .Id("cad-match")
                                .Height(28));
        }
        if (!model.pieces_.empty() && op.tool_ >= T::BOX && op.tool_ <= T::DISK) {
            params.Children(Hint("@cadPlacement"));
        }
        if (draft.rejected_) {
            params.Children(Hint(FailureHint(draft, model), true).Id("cad-error"));
            if (op.tool_ == T::SLICE && op.amount_ != 0.) {
                params.Children(
                    Button("@cadCenterCut", Bind(send, C::SURFACE_AMOUNT, 0), "cad-slice", kField)
                        .Id("cad-center-cut")
                        .Height(26));
            }
        } else if (IsBlend(op.tool_)) {
            params.Children(Label(
                                "D " + Translate("@meshDistance") + "    C " + Translate("@bevel") +
                                    "    A " + Translate("@cadAngle"),
                                kCaptionSize,
                                kMuted,
                                "center")
                                .Attr("text-overflow", "ellipsis"));
        } else if (draft.InCut()) {
            if (draft.candidate_) {
                auto& result = *draft.candidate_->surface_;
                auto  pieces = draft.CuttingCurves() ? result.curves_.size() - model.curves_.size()
                                                     : result.pieces_.size() - model.pieces_.size();
                params.Children(
                    Label(
                        std::format(
                            "{}    +{}",
                            Translate(draft.CuttingCurves() ? "@cadCurve" : "@cadParts"),
                            pieces),
                        kCaptionSize,
                        kMuted,
                        "center")
                        .Id("cad-cut-result"));
            } else if (draft.picking_tools_) {
                params.Children(
                    Hint(draft.CuttingCurves() ? "@cadCurveCutHelp" : "@cadSolidCutHelp"));
            }
        } else if (op.tool_ == T::MIRROR || op.tool_ == T::SLICE || op.tool_ == T::BORE) {
            params.Children(Hint("@cadCenter"));
        } else if (op.Sketch()) {
            params.Children(Hint(
                draft.Drawing()                               ? "@cadSnap"
                : op.Outline()                                ? "@cadOutlineHint"
                : op.Through()                                ? "@cadAll"
                : op.profile_->mode_ == ProfileMode::SEPARATE ? "@cadDrag"
                                                              : "@cadSigned"));
        } else if (op.TwoSided()) {
            params.Children(Label(
                "D  " + Translate("@meshDistance") + "     S  " + Translate("@cadSymmetric"),
                kCaptionSize,
                kMuted,
                "center"));
        } else if (draft.offset_guide_) {
            params.Children(Hint(draft.offset_guide_->fitted_ ? "@cadOffsetFit" : "@cadOffsetHelp"));
        } else if (!draft.Immediate() && !op.Stroke()) {
            params.Children(Hint("@cadDrag"));
        }
        const int index = int(Current(op));
        if (draft.engaged_ && (!draft.Immediate() || op.Boolean() || op.CurveEdit())) {
            auto panel  = SectionSurface().Id("cad-command").Height("auto");
            auto header = Row(6).Height(36).Children(
                Icon("cad-grip", 12),
                Icon(
                    draft.motion_  ? icons[int(draft.motion_->kind_)]
                    : op.Boolean() ? "cad-boolean"
                                   : icons[index],
                    16),
                Label(
                    draft.motion_   ? "@cadOperand"
                    : op.Boolean()  ? "@boolean"
                    : draft.InCut() ? (draft.CuttingCurves() ? "@cadCutCurves" : "@cadCutBodies")
                                    : titles[index])
                    .Id("cad-command-title")
                    .Attr("flex-shrink", 1)
                    .Attr("text-overflow", "ellipsis"),
                Space(),
                Label(
                    draft.motion_                                          ? (draft.digits_.empty()
                                                                                  ? std::format(
                                               "{:.3f} {}",
                                               draft.motion_->value_,
                                               SurfaceUnit(draft.motion_->kind_))
                                                                                  : draft.digits_ + " " +
                                               std::string(SurfaceUnit(draft.motion_->kind_)))
                    : op.rebuild_ && draft.candidate_ && RebuildPreview(*draft.candidate_->surface_)
                        ? std::format("{} {}", RebuildPreview(*draft.candidate_->surface_)->points_,
                                      Translate("@cadControlPoint"))
                    : draft.InCut()                                        ? std::string("C")
                    : draft.Immediate() || draft.Drawing() || op.Through() || op.Outline() ? std::string{}
                    : ActiveNumber(draft) + (ActiveUnit(draft).empty() ? "" : " " + std::string(ActiveUnit(draft))),
                    kCaptionSize,
                    draft.rejected_ ? Tone("#ffbd72", "#9a4705")
                    : draft.typing_ ? kBlue
                                    : kMuted)
                    .Id("cad-distance"),
                Glyph(
                    draft.collapsed_ ? "chevron-right" : "chevron-down",
                    titles[index],
                    Bind(send, C::SURFACE_COLLAPSE))
                    .Id("cad-collapse"));
            panel.Children(std::move(header));
            if (!draft.collapsed_) {
                panel.Children(
                    SectionRule(),
                    Build::Column()
                        .Gap(9)
                        .Attr("padding-top", 9)
                        .Attr("padding-bottom", 10)
                        .Children(std::move(params), Actions(draft, send)));
            }
            slots.overlay_ = std::move(panel);
        } else if (op.profile_) {
            stack.Children(Section(
                titles[index],
                icons[index],
                std::move(params),
                Glyph("edit-flip", "@cadRedraw", Bind(send, C::SURFACE_REDRAW))));
        } else if (draft.engaged_ || draft.Active()) {
            stack.Children(Section(titles[index], icons[index], std::move(params)));
        }
        // Expose toolbar overflow by name. Confirmation stays pinned below the inspector.
        size_t start = state.edit_width_ >= 640 ? 5 : op.domain_ == D::EDGE ? 3 : 0;
        if (!op.Boolean() && (op.tool_ < T::BOX || IsBlend(op.tool_)) && tools.size() > 1 &&
            start < tools.size()) {
            auto more = Build::Column().Gap(4);
            for (size_t i = start; i < tools.size(); i += 2) {
                auto row = Row(4);
                for (size_t j = i; j < std::min(i + 2, tools.size()); ++j) {
                    auto t = tools[j];
                    row.Children(Button(
                                     titles[int(t)],
                                     Bind(send, C::SURFACE_TOOL, int(t)),
                                     icons[int(t)],
                                     t == Current(op) ? kBlue : kField)
                                     .IconSize(15)
                                     .Grow(1)
                                     .Attr("flex-basis", 0)
                                     .Height(28)
                                     .PaddingHorizontal(3)
                                     .Enabled(!draft.accept_));
                }
                more.Children(std::move(row));
            }
            stack.Children(Section(
                "@cadCommands",
                "search",
                std::move(more),
                Glyph("search", "@search", Bind(send, C::SURFACE_FIND))));
        }
    }
    const auto& view = draft.view_;
    stack.Children(InspectorSection(
        draft,
        send,
        SurfaceSection::DISPLAY,
        "@surfaceShading",
        "sculpt-matcap",
        Build::Column().Gap(1).Children(
            SurfaceMatcaps(state, send),
            SectionRule(),
            ToggleCell(
                "@cadEdges", draft.wire_, Bind(send, C::SURFACE_WIRE), "wire", true, "cad-wire"),
            ToggleCell(
                "@cadShowCurves",
                view.curves_,
                Bind(send, C::SURFACE_VISIBILITY, 0),
                "cad-spline",
                true,
                "cad-curves"),
            ToggleCell(
                "@cadShowFaces",
                view.faces_,
                Bind(send, C::SURFACE_VISIBILITY, 1),
                "cad-pick-face",
                true,
                "cad-faces"))));
    auto snaps = Build::Column().Gap(3).Children(
        ToggleCell(
            "@cadSnaps", draft.snap_, Bind(send, C::SURFACE_SNAP), "snap", true, "cad-snaps"),
        Button(
            "@cadSnapTypes",
            Bind(send, C::SURFACE_SNAP_KIND, 0),
            view.snaps_open_ ? "chevron-down" : "chevron-right",
            kField)
            .Id("cad-snap-expand")
            .Height(27)
            .Attr("text-align", "left"));
    if (view.snaps_open_) {
        const std::array flags{
            view.controls_, view.edges_, view.curve_points_, view.face_points_, view.axes_};
        constexpr std::array labels{
            "@cadControlSnap", "@line", "@cadCurve", "@face", "@cadAxisSnap"};
        for (size_t i = 0; i < flags.size(); ++i) {
            snaps.Children(ToggleCell(
                labels[i],
                flags[i],
                Bind(send, C::SURFACE_SNAP_KIND, i + 1),
                "",
                true,
                "cad-snap-kind-" + std::to_string(i)));
        }
    }
    snaps.Children(
        SectionRule(),
        ToggleCell(
            "@cadGridSnap", draft.grid_, Bind(send, C::SURFACE_GRID), "grid3x3", true, "cad-grid"),
        Row(3).Height(28).Children(
            Glyph("minus", "@cadGridSnap", Bind(send, C::SURFACE_GRID_STEP, -1))
                .Width(28)
                .Id("cad-grid-down")
                .Enabled(view.spacing_ > 0),
            Label(std::format("{} mm", view.Step()), kBodySize, kText, "center")
                .Grow(1)
                .Height(26)
                .Background(kField)
                .Radius(5),
            Glyph("plus", "@cadGridSnap", Bind(send, C::SURFACE_GRID_STEP, 1))
                .Width(28)
                .Id("cad-grid-up")
                .Enabled(view.spacing_ < 9)));
    stack.Children(InspectorSection(
        draft,
        send,
        SurfaceSection::CAMERA,
        "@camera",
        "orbit",
        Build::Column().Gap(5).Children(
            Row(4).Children(
                Button(
                    "@perspective",
                    Bind(send, C::PROJECTION, 1),
                    "cube",
                    state.ViewPerspective() ? kBlue : kField)
                    .Grow(1),
                Button(
                    "@parallel",
                    Bind(send, C::PROJECTION, 0),
                    "box",
                    state.ViewPerspective() ? kField : kBlue)
                    .Grow(1)),
            SurfaceLens(state, send),
            Row(6).Children(
                Glyph("pointer", "@select", Bind(send, C::TOOL, int(ViewportTool::SELECT))),
                Glyph("hand", "@handTool", Bind(send, C::TOOL, int(ViewportTool::HAND))),
                Space(),
                Glyph("focus", "@frameSelection", Bind(send, C::VIEW_FRAME, 0))
                    .Enabled(draft.Selected() || draft.curve_ || !draft.curve_group_.empty()),
                Glyph("frame-all", "@frameAll", Bind(send, C::VIEW_FRAME, 1)),
                Glyph("orbit", "@orbit", Bind(send, C::ORBIT)).Id("orbit-trigger")))));
    stack.Children(InspectorSection(
        draft, send, SurfaceSection::SNAPS, "@cadSnapping", "snap", std::move(snaps)));
    const auto& shown = draft.candidate_ ? *draft.candidate_->surface_ : model;
    size_t      faces = 0, edges = 0, points = 0, bodies = 0;
    for (const auto& p : shown.pieces_) {
        bodies += p.kind_ == SurfaceKind::SOLID;
        faces += p.faces_;
        edges += std::ranges::count_if(p.edges_, [](const auto& edge) { return edge.size() >= 2; });
        points += p.points_.size();
    }
    auto stat = [](Key name, size_t count) {
        return Row(5).Height(24).Children(
            Label(name, kBodySize, kMuted), Space(), Label(std::to_string(count)));
    };
    auto stats = Build::Column().Children(stat("@cadBody", bodies));
    if (bodies < shown.pieces_.size()) {
        stats.Children(stat("@cadPatch", shown.pieces_.size() - bodies));
    }
    stats.Children(
        stat("@face", faces),
        stat("@line", edges),
        stat("@cadCurve", shown.curves_.size()),
        stat("@point", points));
    stack.Children(InspectorSection(
        draft, send, SurfaceSection::GEOMETRY, "@cadGeometry", "cad-face", std::move(stats)));
    if (!draft.Active()) {
        const SurfaceContents contents(model);
        auto exports = Build::Column().Gap(5);
        if (contents.Mixed()) {
            auto freeTitle = contents.patches_ ? (contents.curves_ ? "@cadStepFree" : "@cadStepPatches")
                                               : "@cadStepCurves";
            exports.Children(
                Button("@cadStepAll", Bind(send, C::SURFACE_EXPORT, 0), "save", kField)
                    .Id("cad-export-all"),
                Button("@cadStepParts", Bind(send, C::SURFACE_EXPORT, int(SurfaceExport::PARTS)),
                       "cad-pick-body", kField).Id("cad-export-parts"),
                Button(freeTitle, Bind(send, C::SURFACE_EXPORT, int(SurfaceExport::FREE)),
                       "cad-patch", kField).Id("cad-export-free"),
                Hint("@cadLocal"));
        } else {
            auto row = Row(4).Children(
                Button("STEP", Bind(send, C::SURFACE_EXPORT, 0), "save", kField).Grow(1));
            if (!contents.parts_)
                row.Children(Button("IGES", Bind(send, C::SURFACE_EXPORT, 1), "save", kField).Grow(1));
            exports.Children(std::move(row), Hint("@cadLocal"));
        }
        if (!state.file_status_.empty()) {
            exports.Children(Hint(state.file_status_, state.file_status_ == "@cadExportError"));
        }
        stack.Children(InspectorSection(
            draft, send, SurfaceSection::EXPORT, "@export", "save", std::move(exports)));
    }
    return stack;
}
}

Node PlaneBadge(const SurfaceDraft& draft, const Dispatch& send) {
    auto label = Translate(planeNames[int(draft.work_.source_)]);
    if (draft.work_.offset_ != 0) {
        label += std::format("  {:+g} mm", draft.work_.offset_);
    }
    return Row(2)
        .Padding(3)
        .Height(34)
        .Radius(9)
        .Background(Tone("#202124", "#fcfcfd"))
        .Children(
            Glyph("close", "@cadAutoOp", Bind(send, C::SURFACE_PLANE))
                .Id("cad-plane-clear")
                .Width(28)
                .Height(28)
                .IconSize(15)
                .Enabled(CanChangePlane(draft)),
            Button(label, Bind(send, C::SURFACE_NORMAL), "cad-plane", kField)
                .Id("cad-plane-normal")
                .IconSize(15)
                .Height(28)
                .Grow(1)
                .Attr("flex-basis", 0));
}

void MountSurface(Slots& slots, const State& state, const Dispatch& send) {
    const auto& draft  = state.surface_;
    const auto& model  = *state.objects_[state.active_].version_->surface_;
    const auto  tools  = SurfaceTools(model, draft.op_, draft.seeds_.size());
    auto        bar    = Row(2).Grow(1);
    const bool  labels = state.edit_width_ >= 960;
    for (int i : {1, 2, 3, 4}) {
        auto       action = Bind(send, C::SURFACE_TOGGLE, i);
        const bool active = draft.Allows(D(i));
        auto filter = labels ? Button(names[i], action, symbols[i], active ? kBlue : "transparent")
                             : Glyph(symbols[i], names[i], action, active);
        bar.Children(filter.Enabled(!draft.InCut()).Id("tip-" + std::string(names[i]))
                         .IconSize(kToolbarIconSize)
                         .Attr("accessibility-label", Translate(names[i]) + "    " + shortcuts[i]));
    }
    if (!tools.empty() && state.edit_width_ >= 640) {
        bar.Children(Row(10).Width(11).Center().Children(HeaderDivider()));
        for (size_t j = 0; j < std::min<size_t>(tools.size(), 5); ++j) {
            bar.Children(ToolButton(
                tools[j], draft, send, state.edit_width_ >= 1150 && tools.size() <= 3, true));
        }
    }
    if (state.edit_width_ >= 300) {
        bar.Children(Glyph("search", "@cadCommands", Bind(send, C::SURFACE_FIND), draft.finder_)
                         .Id("tip-@cadCommands"));
    }
    if (!draft.InCut() && draft.Selected() && state.edit_width_ >= 460) {
        bar.Children(Space());
        if (!draft.Immediate() && !draft.Drawing() && !draft.op_.Through() && !draft.op_.Outline()) {
            bar.Children(
                Label(
                    ActiveNumber(draft),
                    kBodySize,
                    kText,
                    "right")
                    .Id("surface-live")
                    .Width(92),
                Label(
                    ActiveUnit(draft),
                    kCaptionSize,
                    kMuted)
                    .Width(23));
        }
        bar.Children(Glyph("deselect-all", "@deselectAll", Bind(send, C::SURFACE_CLEAR))
                         .Id("tip-@deselectAll"));
    }
    slots.header_ = std::move(bar);
    auto rail     = Build::Column().Padding(kRailGap).Gap(kRailGap).Radius(9).Background(
        Tone("#202124", "#fcfcfd"));
    for (auto t :
         {T::LINE,
          T::SPLINE,
          T::CENTER_CIRCLE,
          T::HEXAGON,
          T::SPIRAL,
          T::RECTANGLE,
          T::BRIDGE,
          T::TRIM,
          T::SPLIT_CURVE,
          T::BALL,
          T::BOX,
          T::CYLINDER}) {
        const int  i       = int(t);
        const bool active = t == T::CENTER_CIRCLE ?
                            CircularTool(draft.pending_.value_or(draft.op_.tool_)) :
                            (draft.pending_ == t || (draft.engaged_ && draft.op_.tool_ == t));
        auto command = ToolChoice(t).command_;
        rail.Children(RailButton(
                          t == T::BALL ? "cad-disk" : icons[i],
                          titles[i],
                          active ? Bind(send, C::SURFACE_CANCEL) : Bind(send, command, i),
                          active)
                          .Width(kRailSize)
                          .Height(30)
                          .IconSize(17)
                          .Id("tip-rail-" + std::string(titles[i]))
                          .Enabled(
                              !draft.accept_ && (active || !draft.Active()) &&
                              (!SurfaceOperation{t}.CurveEdit() || model.curves_.size() >= (t == T::BRIDGE ? 2 : 1)))
                          .Attr("button-color", active ? kBlue : "transparent"));
    }
    const bool measuring = state.tool_ == ViewportTool::MEASURE;
    rail.Children(
        RailButton(
            "cad-measure",
            "@measure",
            Bind(send, C::TOOL, int(measuring ? ViewportTool::SELECT : ViewportTool::MEASURE)),
            measuring)
            .Width(kRailSize)
            .Height(30)
            .IconSize(17)
            .Id("tip-rail-@measure")
            .Enabled(!draft.Active() && !draft.InBoolean() && !draft.pending_)
            .Attr("button-color", measuring ? kBlue : "transparent"));
    auto dock = Row(2).Padding(4).Radius(9).Background(Tone("#202124", "#fcfcfd"));
    for (auto t :
         {T::MOVE, T::ROTATE, T::SCALE, T::COPY, T::UNION, T::LINEAR_ARRAY, T::RADIAL_ARRAY}) {
        bool        start = t == T::UNION || t == T::LINEAR_ARRAY || t == T::RADIAL_ARRAY;
        const char* icon  = t == T::COPY           ? "cad-duplicate"
                            : t == T::UNION        ? "cad-boolean"
                            : t == T::LINEAR_ARRAY ? "cad-row"
                            : t == T::RADIAL_ARRAY ? "cad-orbit"
                                                   : icons[int(t)];
        auto        name  = t == T::UNION ? "@boolean" : titles[int(t)];
        const bool  placement =
            draft.InBoolean() && (t == T::MOVE || t == T::ROTATE || t == T::SCALE);
        bool selected =
            draft.motion_ ? draft.motion_->kind_ == t
                          : draft.pending_ == t ||
                                (draft.engaged_ &&
                                 (draft.op_.tool_ == t || (t == T::UNION && draft.op_.Boolean())));
        dock.Children(
            Glyph(
                icon,
                name,
                Bind(
                    send,
                    placement ? C::SURFACE_BOOL_MOTION
                    : start   ? C::SURFACE_BEGIN
                              : C::SURFACE_TOOL,
                    int(t)),
                selected)
                .Width(31)
                .Height(30)
                .IconSize(17)
                .Id("cad-dock-" + std::string(name))
                .Enabled(
                    !draft.accept_ &&
                    (placement ? (draft.HasOperands() && !draft.pending_ && !draft.motion_)
                     : start   ? !draft.Active()
                               : std::ranges::find(tools, t) != tools.end())));
    }
    dock.Children(Glyph("cad-more", "@cadMore", Bind(send, C::SURFACE_MORE), draft.more_)
                      .Id("cad-more")
                      .Width(31)
                      .Height(30));
    slots.navigation_ = Row(5).Children(
        Glyph("search", "@cadCommands", Bind(send, C::SURFACE_FIND), draft.finder_)
            .Id("cad-find")
            .Width(38)
            .Height(38)
            .Radius(9)
            .Attr("button-color", draft.finder_ ? kBlue : Tone("#202124", "#fcfcfd")),
        std::move(dock));
    if (draft.view_.rail_) {
        slots.tools_ = std::move(rail);
    } else {
        // Workspace slots already contain the default object toolbar.
        slots.tools_.reset();
    }
    slots.properties_ = Properties(slots, state, send, tools);
    if (slots.overlay_) {
        // Capture only the title strip. Leave the chevron, close button and fields independent.
        slots.overlay_->Children(Build::Column()
                                     .Id("cad-grip")
                                     .Height(35)
                                     .Attr("position", "absolute")
                                     .Attr("left", 0)
                                     .Attr("right", 48)
                                     .Attr("top", 0));
        slots.overlay_->Radius(10)
            .Background(Tone("#252629", "#f6f7f9"))
            .Attr(
                "box-shadow",
                Tone(
                    "0 6px 18px -3px #69000000, inset 0 0 0 0.5px #33ffffff, inset 0 1px 0 "
                    "#19ffffff",
                    "0 6px 18px -3px #3623364b, inset 0 0 0 0.5px #26193450, inset 0 1px 0 "
                    "#ffffffff"));
    }
    if (draft.Active() || draft.engaged_) {
        if (!slots.overlay_ || draft.collapsed_) {
            slots.footer_ = Actions(draft, send);
        }
    } else {
        slots.footer_ = Primary("@editDone", "check", Bind(send, C::MODE, int(Mode::OBJECT)));
    }
    if (measuring) {
        slots.status_ = Row(10)
                            .Height(kStatusHeight)
                            .PaddingHorizontal(16)
                            .Children(
                                Icon("cad-measure", 14),
                                Label("@measure", kCaptionSize),
                                Label("@measureHint", kCaptionSize, kMuted),
                                Label("Esc", kCaptionSize),
                                Label("@cancel", kCaptionSize, kMuted));
        return;
    }
    if (draft.InCut()) {
        slots.status_ = Row(9)
                            .Height(kStatusHeight)
                            .PaddingHorizontal(16)
                            .Children(
                                Label("C", kCaptionSize),
                                Label(
                                    draft.CuttingCurves() ? "@cadCutBodies" : "@cadCutCurves",
                                    kCaptionSize,
                                    kMuted),
                                Label("S", kCaptionSize),
                                Label("@cadCutScreen", kCaptionSize, kMuted),
                                Label(draft.CuttingCurves() ? "Tab" : "E", kCaptionSize),
                                Label("@cadCutExtend", kCaptionSize, kMuted),
                                Label("Shift", kCaptionSize),
                                Label("@meshToggle", kCaptionSize, kMuted),
                                Label("⌫", kCaptionSize),
                                Label("@undo", kCaptionSize, kMuted));
        return;
    }
    if (draft.motion_) {
        slots.status_ =
            Row(10)
                .Height(kStatusHeight)
                .PaddingHorizontal(16)
                .Children(
                    Icon(icons[int(draft.motion_->kind_)], 14),
                    Label(titles[int(draft.motion_->kind_)], kCaptionSize),
                    Label("@cadOperand", kCaptionSize, kMuted),
                    Label(draft.motion_->kind_ == T::SCALE ? "" : "X / Y / Z", kCaptionSize),
                    Label("Shift", kCaptionSize),
                    Label("@cadFine", kCaptionSize, kMuted),
                    Label("Enter", kCaptionSize),
                    Label("@applyMesh", kCaptionSize, kMuted),
                    Label("Esc", kCaptionSize),
                    Label("@cancel", kCaptionSize, kMuted));
        return;
    }
    if (draft.op_.SolidExtrude() && !draft.finder_ && draft.engaged_) {
        auto row = Row(8).Height(kStatusHeight).PaddingHorizontal(16);
        if (draft.picking_extrude_targets_) {
            row.Children(
                Icon("mouse-left", 12),
                Label("@cadTarget", kCaptionSize),
                Label("Shift", kCaptionSize),
                Label("@meshToggle", kCaptionSize, kMuted),
                Label("Enter", kCaptionSize),
                Label("@applyMesh", kCaptionSize, kMuted),
                Label("Esc", kCaptionSize),
                Label("@cancel", kCaptionSize, kMuted));
        } else {
            constexpr std::array keys{"B", "Q", "W", "⇧ E", "⇧ Q", "T", "D", "S"};
            constexpr std::array labels{
                "@cadSeparate",
                "@cadUnion",
                "@cadCut",
                "@cadIntersect",
                "@cadSlice",
                "@cadKeep",
                "@meshDistance",
                "@cadSymmetric"};
            for (size_t i = 0; i < keys.size(); ++i) {
                if (i == 5 && !draft.extrusion_.Combining()) {
                    continue;
                }
                row.Children(
                    Label(keys[i], kCaptionSize, kText), Label(labels[i], kCaptionSize, kMuted));
            }
        }
        slots.status_ = std::move(row);
        return;
    }
    if (draft.InBoolean() && !draft.finder_) {
        auto                 row = Row(9).Height(kStatusHeight).PaddingHorizontal(16);
        constexpr std::array keys{"Q", "W", "⇧ E", "⇧ Q", "T", "Shift", "Enter", "Esc"};
        constexpr std::array labels{
            "@cadUnion",
            "@cadCut",
            "@cadIntersect",
            "@cadSlice",
            "@cadKeep",
            "@meshToggle",
            "@applyMesh",
            "@cancel"};
        for (size_t i = 0; i < keys.size(); ++i) {
            row.Children(
                Label(keys[i], kCaptionSize, kText), Label(labels[i], kCaptionSize, kMuted));
        }
        if (draft.HasOperands() && !draft.pending_) {
            row.Children(
                Label("G / R / S", kCaptionSize), Label("@cadOperand", kCaptionSize, kMuted));
        }
        slots.status_ = std::move(row);
        return;
    }
    if (auto t = draft.pending_.value_or(draft.op_.tool_); CircularTool(t) && !draft.finder_) {
        auto row = Row(12).Height(kStatusHeight).PaddingHorizontal(16);
        row.Children(Icon("mouse-left", 12), Label(CirclePrompt(t, draft.op_.path_.size()), kCaptionSize, kMuted),
                     Label("Tab", kCaptionSize), Label("@cadDimensions", kCaptionSize, kMuted));
        if (CanFlipArc(t)) row.Children(Label("D", kCaptionSize), Label("@cadFlipArc", kCaptionSize, kMuted));
        if (CanTiltCircle(t)) row.Children(Label("V", kCaptionSize), Label("@cadTiltCircle", kCaptionSize, kMuted));
        row.Children(Label("Esc", kCaptionSize), Label("@cancel", kCaptionSize, kMuted));
        slots.status_ = std::move(row);
        return;
    }
    if ((draft.UsingSpline() || draft.pending_ == T::LINE || draft.op_.tool_ == T::LINE) &&
        !draft.finder_) {
        slots.status_ =
            Row(12)
                .Height(kStatusHeight)
                .PaddingHorizontal(16)
                .Children(
                    Icon("mouse-left", 12),
                    Label(draft.pending_ ? "@cadPlanePick" : "@cadPath", kCaptionSize, kMuted),
                    Label("Tab", kCaptionSize, kText),
                    Label(
                        !draft.UsingSpline()                        ? "@cadStrokeLength"
                        : draft.spline_mode_ == SplineMode::THROUGH ? "@cadControlPoint"
                                                                    : "@cadThroughPoint",
                        kCaptionSize,
                        kMuted),
                    Label("X / Y / Z", kCaptionSize, kText),
                    Label("@cadConstrain", kCaptionSize, kMuted),
                    Label("Esc", kCaptionSize, kText),
                    Label("@cancel", kCaptionSize, kMuted));
        return;
    }
    slots.status_ = Row(14)
                        .Height(kStatusHeight)
                        .PaddingHorizontal(16)
                        .Children(
                            Label("F", kCaptionSize, kText),
                            Label("@cadCommands", kCaptionSize, kMuted),
                            Icon("mouse-left", 12),
                            Label(
                                draft.op_.bridge_ && !draft.pending_ ? "@cadDrag"
                                : draft.op_.CurveEdit()              ? "@cadPickCurve"
                                : draft.Drawing()                    ? "@cadDraw"
                                : draft.op_.Through()                ? "@applyMesh"
                                : draft.Selected()                   ? "@cadDrag"
                                                                     : "@select",
                                kCaptionSize,
                                kMuted),
                            Label(draft.op_.Through() ? "N" : "Shift", kCaptionSize, kText),
                            Label(
                                draft.op_.Through() ? "@cadNormal"
                                : draft.Drawing()   ? "@cadConstrain"
                                : draft.Selected()  ? "@cadFine"
                                                    : "@meshToggle",
                                kCaptionSize,
                                kMuted),
                            Label("Enter", kCaptionSize, kText),
                            Label("@applyMesh", kCaptionSize, kMuted),
                            Label("Esc", kCaptionSize, kText),
                            Label("@cancel", kCaptionSize, kMuted));
}
}
