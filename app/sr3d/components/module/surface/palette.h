/** @file palette.h
 * @brief Shared command definitions for keyboard, palette and contextual actions.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_PALETTE_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_PALETTE_H
#include "tools.h"
#include "visibility.h"
#include "../base/state.h"
#include "app/sr3d/event/command.h"
#include <tuple>
#include <format>
#include <string_view>

namespace XOS::Sr3d::Detail {
namespace SurfaceLabels {
inline constexpr std::array titles{
    "@cadPush",   "@edgeRound",   "@cadG2",      "@cadShell",   "@bevel",      "@position",
    "@rotation",  "@scale",       "@meshSolid",  "@cadUnion",   "@cadCut",     "@cadIntersect",
    "@cadU",      "@cadV",        "@cadReverse", "@bevel",      "@cadCopy",    "@meshMirror",
    "@cadCutBodies",  "@cadHole",     "@extrude",    "@cadRevolve", "@cadRuled",   "@cadSweep",
    "@cadWeight", "@cadSplitU",   "@cadSplitV",  "@cadDegreeU", "@cadDegreeV", "@meshDelete",
    "@cadDraft",  "@cadVariable", "@cadSides",   "@cadLinear",  "@cadRadial",  "@shape0",
    "@shape1",    "@shape2",      "@cadPatch",   "@cadTube",    "@cadDisk",    "@cadRect",
    "@cadCircle", "@cadPolygon",  "@cadChord",   "@cadAngled",  "@cadLine",    "@cadSpline",
    "@cadSpiral", "@cadBridge",   "@cadTrim",    "@cadSegment", "@cadControlPoint",
    "@cadCenterCircle", "@cadTwoCircle", "@cadThreeCircle", "@cadCenterArc", "@cadThreeArc",
    "@cadTangentArc", "@cadConic", "@cadJoinCurves", "@cadUnjoinCurve", "@cadOffsetCurve", "@cadRebuild"};
inline constexpr std::array icons{
    "cad-push",     "cad-round",    "cad-g2",       "cad-shell",    "cad-chamfer",  "move",
    "rotate3d",     "scaling",      "square-stack", "cad-union",    "cad-cut",      "cad-intersect",
    "cad-u",        "cad-v",        "edit-flip",    "cad-chamfer",  "copy",         "edit-mirror",
    "cad-slice",    "hole",         "edit-extrude", "cad-revolve",  "cad-ruled",    "cad-sweep",
    "cad-weight",   "cad-split-u",  "cad-split-v",  "cad-degree-u", "cad-degree-v", "tree-trash",
    "cad-draft",    "cad-variable", "cad-sides",    "cad-linear",   "cad-radial",   "cad-block",
    "cad-cylinder", "shape-2",      "cad-patch",    "cad-tube",     "cad-disk",     "cad-rectangle",
    "cad-circle",   "cad-hexagon",  "cad-chord",    "cad-angled",   "cad-line",     "cad-spline",
    "cad-spiral",   "cad-bridge",   "cad-trim",     "cad-segment", "cad-point",
    "cad-center-circle", "cad-two-circle", "cad-three-circle", "cad-center-arc", "cad-three-arc",
    "cad-tangent-arc", "cad-round", "cad-bridge", "cad-segment", "cad-offset-curve", "cad-rebuild"};
static_assert(icons.size() == titles.size() && icons.size() == SurfaceKeywords.size());

}

inline std::string RebuildErrorText(double deviation) {
    if (deviation == 0.) return "0 mm";
    if (deviation < .0001) return "< 0.0001 mm";
    return std::format("{:.4g} mm", deviation);
}

struct SurfaceChoice {
    Command          command_;
    int              value_;
    std::string_view title_, icon_, shortcut_, keyword_;
    bool             enabled_ = true;
};

inline std::string_view SurfaceShortcut(SurfaceTool t) {
    using T = SurfaceTool;
    switch (t) {
    case T::OFFSET_CURVE: return "O";
    case T::JOIN_CURVES:  return "J";
    case T::UNJOIN_CURVE: return "⌥J";
    case T::LINE:         return "⇧A";
    case T::DELETE_PIECE: return "⇧⌫";
    case T::CENTER_CIRCLE: return "⇧C";
    case T::COPY:         return "⇧D";
    case T::UNION:        return "Q";
    case T::BRIDGE:       return "⇧B";
    case T::TRIM:         return "T";
    case T::MOVE:         return "G";
    case T::ROTATE:       return "R";
    case T::SCALE:        return "S";
    case T::MIRROR:       return "⌥X";
    case T::ROUND:        return "B";
    case T::EXTRUDE:
    case T::PUSH:         return "E";
    case T::RULED:        return "L";
    case T::SWEEP:        return "⇧P";
    case T::SLICE:
    case T::CHAMFER:      return "C";
    case T::ANGLED:       return "A";
    default:              return {};
    }
}

inline SurfaceChoice ToolChoice(SurfaceTool t) {
    using T       = SurfaceTool;
    using C       = Command;
    const int i   = int(t);
    auto      cmd = C::SURFACE_TOOL;
    if (t >= T::BOX && t <= T::DISK) {
        cmd = C::SURFACE_CREATE;
    } else if (SurfaceOperation{t}.Sketch() || SurfaceOperation{t}.Stroke()) {
        cmd = C::SURFACE_DRAW;
    } else if (t == T::UNION || t == T::SLICE || t == T::RADIAL_ARRAY ||
               t == T::LINEAR_ARRAY || (SurfaceOperation{t}.CurveEdit() && !SurfaceOperation{t}.ChainEdit() && t != T::OFFSET_CURVE && t != T::REBUILD_CURVE)) {
        cmd = C::SURFACE_BEGIN;
    }
    return {
        cmd,
        i,
        t == T::UNION ? "@boolean" : SurfaceLabels::titles[i],
        t == T::UNION ? "cad-boolean" : SurfaceLabels::icons[i],
        SurfaceShortcut(t),
        SurfaceKeywords[i]};
}

inline std::vector<SurfaceChoice> SurfaceChoices(
    const SurfaceModel& model,
    const SurfaceDraft& draft) {
    using C = Command;
    using T = SurfaceTool;
    using D = SurfaceDomain;
    std::vector<SurfaceChoice> list;
    const auto                 available = SurfaceTools(model, draft.op_, draft.seeds_.size());
    auto       has      = [&](T t) { return std::ranges::find(available, t) != available.end(); };
    const bool idle     = !draft.Active() && !draft.pending_ && !draft.matching_ && !draft.accept_;
    const bool canMatch = has(T::RECTANGLE) && draft.op_.tool_ == T::PUSH;
    const SurfaceChoice match{
        C::SURFACE_MATCH, 0, "@cadMatch", "cad-face", "M", "MATCH FACE", canMatch};
    if (draft.more_) {
        // Preserve order while making the selection requirements visible.
        for (auto t :
             {T::MIRROR,
              T::SLICE,
              T::SHELL,
              T::THICKEN,
              T::RULED,
              T::SWEEP,
              T::REVOLVE,
              T::EXTRUDE,
              T::DEGREE_U,
              T::DEGREE_V,
              T::ROUND,
              T::DRAFT}) {
            auto choice = ToolChoice(t);
            choice.enabled_ =
                (has(t) || ((t == T::EXTRUDE || t == T::SLICE) && idle && !draft.Selected())) &&
                !draft.accept_;
            list.push_back(choice);
        }
        if (idle && (draft.curve_ || !draft.curve_group_.empty())) list.push_back(ToolChoice(T::REBUILD_CURVE));
        list.push_back(match);
        return list;
    }
    auto append = [&](SurfaceChoice choice) {
        if (draft.query_.empty() || choice.keyword_.find(draft.query_) != std::string_view::npos) {
            list.push_back(choice);
        }
    };
    for (auto t : SurfaceMatches(model, draft)) {
        auto action = ToolChoice(t);
        if (t == T::RECTANGLE && idle) {
            action.command_ = C::SURFACE_RECTANGLE;
            action.value_ = int(RectangleMode::CORNER);
            action.title_ = "@cadCornerRect";
        }
        if (t == T::SPLINE && idle) {
            action.command_ = C::SURFACE_CURVE_DRAW;
            action.value_   = int(SplineMode::THROUGH);
        }
        list.push_back(action);
    }
    // Fillet Shell operates on the selected edges, including a single edge.
    // Do not infer an all-edge selection from an arbitrary body.
    if (draft.op_.domain_ == D::EDGE && draft.Selected() && has(T::ROUND)) {
        append({C::SURFACE_TOOL, int(T::ROUND), "@cadFilletShell", "cad-round", "", "FILLET SHELL"});
    }
    if (idle) {
        if (!draft.curve_group_.empty()) append(ToolChoice(T::JOIN_CURVES));
        if (draft.curve_ || !draft.curve_group_.empty()) append(ToolChoice(T::REBUILD_CURVE));
        if (!model.curves_.empty() && !draft.Selected()) append(ToolChoice(T::OFFSET_CURVE));
        if (draft.curve_) {
            if (draft.curve_->can_unjoin_) append(ToolChoice(T::UNJOIN_CURVE));
            if (draft.curve_->clamped_) {
                append({C::SURFACE_TOOL, int(T::INSERT_U), "@cadInsertKnot", "cad-u", "", "INSERT KNOT"});
                if (draft.curve_->degree_ < 16)
                    append({C::SURFACE_TOOL, int(T::DEGREE_U), "@cadRaiseDegree", "cad-degree-u", "⇧S",
                            "RAISE DEGREE ELEVATE DEGREE"});
            }
            append({C::SURFACE_TOOL, int(T::REVERSE), "@cadReverseCurve", "rig-swap", "",
                    "REVERSE CURVE DIRECTION FANXIANG"});
        }
        append({C::SURFACE_RECTANGLE, int(RectangleMode::CENTER), "@cadCenterRect",
                "cad-rectangle", "", "CENTER RECTANGLE ZHONGXIN JUXING"});
        append({C::SURFACE_RECTANGLE, int(RectangleMode::THREE_POINT), "@cadThreeRect",
                "cad-rectangle", "", "THREE POINT RECTANGLE 3 POINT RECTANGLE SANDIAN JUXING"});
        append(
            {C::SURFACE_CURVE_DRAW,
             int(SplineMode::CONTROL),
             "@cadControlCurve",
             "cad-spline",
             "",
             "CONTROL POINT CURVE"});
        if (!model.curves_.empty()) {
            append({C::SURFACE_CUT_KIND, 1, "@cadCutCurves", "cad-slice", "C C", "CUT CURVES SPLIT INTERSECTIONS"});
        }
        append({C::SURFACE_ALL, 0, "@cadSelectAll", "cad-pick-body", "A", "SELECT ALL"});
        if (draft.ShortcutNumbers() && !draft.InBoolean()) {
            append({C::SURFACE_ALL, 1, "@cadSelectSolids", "cube", "", "SELECT ALL SOLIDS"});
            append({C::SURFACE_ALL, 2, "@cadSelectSheets", "cad-patch", "", "SELECT ALL SHEETS"});
            const SurfaceContents contents(model);
            append({C::SURFACE_EXPORT, 0, contents.Mixed() ? "@cadStepAll" : "STEP",
                    "cad-pick-body", "⇧⌘E", "EXPORT STEP"});
            if (contents.Mixed()) {
                append({C::SURFACE_EXPORT, int(SurfaceExport::PARTS), "@cadStepParts",
                        "cad-pick-body", "", "EXPORT STEP BODIES SOLIDS"});
                append({C::SURFACE_EXPORT, int(SurfaceExport::FREE), contents.patches_ ?
                        (contents.curves_ ? "@cadStepFree" : "@cadStepPatches") : "@cadStepCurves",
                        "cad-patch", "", "EXPORT STEP CURVES SURFACES"});
            } else {
                if (!contents.parts_)
                    append({C::SURFACE_EXPORT, 1, "IGES", "cad-patch", "", "EXPORT IGES"});
            }
            using H = SurfaceHide;
            if (draft.repeat_) {
                auto t = *draft.repeat_;
                if (ToolChoice(t).command_ != C::SURFACE_TOOL || has(t) || t == T::EXTRUDE) {
                    append(
                        {C::SURFACE_REPEAT, 0, "@cadRepeat", "redo2", "⇧R", "REPEAT LAST COMMAND"});
                }
            }
            if (draft.Selected() && !draft.op_.FromCurve() && !draft.op_.plane_ &&
                !draft.op_.CurveEdit()) {
                append(
                    {C::SURFACE_INVERT, 0, "@meshInvert", "select-area", "⌥A", "INVERT SELECTION"});
                if (draft.op_.domain_ == D::FACE) {
                    append(
                        {C::SURFACE_ADJACENT,
                         0,
                         "@cadAdjacent",
                         "cad-pick-face",
                         "⌃⇧=",
                         "SELECT ADJACENT"});
                }
            }
            if (BodySelection(draft)) {
                append(
                    {C::SURFACE_HIDE,
                     int(H::SELECTED),
                     "@hideSelected",
                     "eye-off",
                     "H",
                     "HIDE SELECTED"});
                append(
                    {C::SURFACE_HIDE,
                     int(H::OTHERS),
                     "@cadHideOthers",
                     "eye-off",
                     "⇧H",
                     "HIDE UNSELECTED"});
                if (!draft.before_isolate_) {
                    append({C::SURFACE_ISOLATE, 0, "@soloSelection", "focus", ".", "ISOLATE"});
                }
            }
            if (draft.before_isolate_) {
                append({C::SURFACE_ISOLATE, 1, "@exitSolo", "focus", "⌥.", "UNISOLATE"});
            }
            if (!draft.hidden_.empty()) {
                append(
                    {C::SURFACE_HIDE,
                     int(H::ALL_VISIBLE),
                     "@revealAll",
                     "eye",
                     "⌥H",
                     "UNHIDE ALL"});
            }
            append(
                {C::SURFACE_HIDE,
                 int(H::INVERT),
                 "@cadInvertHidden",
                 "eye-off",
                 "⌃H",
                 "INVERT HIDDEN"});
        }
        append(
            {C::TOOL,
             int(ViewportTool::MEASURE),
             "@measure",
             "cad-measure",
             "⌃=",
             "MEASURE DISTANCE"});
        if (draft.Selected() || draft.curve_) {
            append({C::SURFACE_CLEAR, 0, "@deselectAll", "deselect-all", "", "DESELECT ALL"});
            append(
                {C::VIEW_FRAME,
                 0,
                 "@frameSelection",
                 "focus",
                 "/",
                 "VIEWPORT FOCUS FRAME SELECTION"});
        }
        if (draft.Selected() && (draft.op_.domain_ != D::BODY || draft.op_.ids_.size() == 1)) {
            append(
                {C::SURFACE_CONVERT,
                 2,
                 "@cadToEdges",
                 "cad-pick-edge",
                 "⌃2",
                 "SELECTION CONVERT TO EDGES"});
            append(
                {C::SURFACE_CONVERT,
                 3,
                 "@cadToFaces",
                 "cad-pick-face",
                 "⌃3",
                 "SELECTION CONVERT TO FACES"});
            append(
                {C::SURFACE_CONVERT,
                 4,
                 "@cadToBody",
                 "cad-pick-body",
                 "⌃4",
                 "SELECTION CONVERT TO SOLIDS"});
        }
        if (canMatch) {
            append(match);
        }
        append(
            {C::SURFACE_FILTER,
             1,
             "@point",
             "cad-pick-point",
             "1",
             "SELECTION MODE CONTROL POINT"});
        append({C::SURFACE_FILTER, 2, "@line", "cad-pick-edge", "2", "SELECTION MODE EDGE"});
        append({C::SURFACE_FILTER, 3, "@face", "cad-pick-face", "3", "SELECTION MODE FACE"});
        append({C::SURFACE_FILTER, 4, "@cadBody", "cad-pick-body", "4", "SELECTION MODE SOLID"});
        append({C::SURFACE_FILTER, 5, "@cadAllTypes", "cad-auto", "5", "SELECTION MODE ALL"});
        append(
            {C::SURFACE_PLANE,
             int(PlaneSource::CAMERA),
             "@cadFromCamera",
             "cad-plane",
             "⌃⇧Space",
             "CREATE CONSTRUCTION PLANE FROM CAMERA"});
        if (SelectionPlane(model, draft.op_)) {
            append(
                {C::SURFACE_PLANE,
                 int(PlaneSource::SELECTION),
                 "@cadFromSelection",
                 "cad-plane",
                 "⇧Space",
                 "SET CONSTRUCTION PLANE TO SELECTION"});
        }
        if (draft.work_.Locked()) {
            append(
                {C::SURFACE_PLANE,
                 0,
                 "@cadResetPlane",
                 "cad-plane",
                 "",
                 "RESET CONSTRUCTION PLANE"});
        }
        append({C::SURFACE_MORE, 0, "@cadSuggested", "cad-more", "⇧F", "SUGGESTED COMMANDS"});
    }
    append({C::SURFACE_XRAY, 0, "@cadXray", "scan-eye", "⌥Z", "VIEWPORT TOGGLE XRAY MODE"});
    append({C::SURFACE_OVERLAYS, 0, "@cadOverlays", "eye", "⌥⇧Z", "VIEWPORT TOGGLE OVERLAYS"});
    append({C::SURFACE_SIDEBAR, 0, "@cadLeftTools", "panel-right", "⌃B", "SIDEBAR TOGGLE LEFT"});
    append({C::SURFACE_SIDEBAR, 1, "@cadRightPanel", "panel-right", "⌃⇧B", "SIDEBAR TOGGLE RIGHT"});
    append({C::SURFACE_WIRE, 0, "@cadEdges", "wire", "", "VIEWPORT TOGGLE EDGES"});
    append(
        {C::SURFACE_VISIBILITY, 0, "@cadShowCurves", "cad-spline", "", "VIEWPORT TOGGLE CURVES"});
    append(
        {C::SURFACE_VISIBILITY, 1, "@cadShowFaces", "cad-pick-face", "", "VIEWPORT TOGGLE FACES"});
    append({C::SURFACE_GRID, 0, "@cadGridSnap", "grid3x3", "", "GRID TOGGLE GRID SNAPPING"});
    append({C::SURFACE_SNAP, 0, "@cadSnaps", "snap", "", "TOGGLE OBJECT SNAPPING"});
    append({C::VIEW_FRAME, 1, "@frameAll", "frame-all", "Home", "FRAME ALL"});
    auto score = [&](const SurfaceChoice& item) {
        const auto pos = item.keyword_.find(draft.query_);
        return std::tuple(pos == 0 ? 0 : 1, pos, item.keyword_);
    };
    std::stable_sort(list.begin(), list.end(), [&](const auto& a, const auto& b) {
        return score(a) < score(b);
    });
    return list;
}
}
#endif
