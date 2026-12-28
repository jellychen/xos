/** @file shortcuts.h
 * @brief Keyboard actions for the surface workspace. Numeric fields and modal tools own their
 * input.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_SHORTCUTS_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_SHORTCUTS_H
#include "navigation.h"
#include "visibility.h"
#include <algorithm>
#include <string_view>

namespace XOS::Sr3d::Detail {

inline std::optional<std::pair<Command, int>> SurfaceShortcutAction(
    const SurfaceDraft& draft,
    const UI::KeyEvent& key) {
    using C = Command;
    using H = SurfaceHide;
    if (!key.pressed_ || draft.finder_ || draft.accept_ || draft.dragging_ || draft.curve_change_) {
        return {};
    }
    auto k = key.symbol_;
    if (k >= 'a' && k <= 'z') {
        k -= 'a' - 'A';
    }
    const bool alt   = key.alt_ && !key.super_ && !key.control_;
    const bool ctrl  = key.control_ && !key.alt_ && !key.super_;
    const bool plain = !key.control_ && !key.super_ && !key.alt_;
    if (alt && k == 'Z') {
        return std::pair{key.shift_ ? C::SURFACE_OVERLAYS : C::SURFACE_XRAY, 0};
    }
    if (ctrl && k == 'B') {
        return std::pair{C::SURFACE_SIDEBAR, int(key.shift_)};
    }
    if (plain && !key.shift_ && draft.engaged_ && draft.op_.TwoSided() &&
        !draft.picking_extrude_targets_ && !draft.more_) {
        if (k == 'F' || k == 'V')
            return std::pair{C::SURFACE_EXTRUDE_PICK, int(k == 'F' ? ExtrudePick::FREE : ExtrudePick::PIVOT)};
        if (draft.PickingExtrusion() && (k == 27 || k == 0xff1b))
            return std::pair{C::SURFACE_EXTRUDE_PICK, 0};
    }
    if (plain && !key.shift_ && draft.InCut()) {
        switch (k) {
        case 'C': return std::pair{C::SURFACE_CUT_KIND, int(!draft.CuttingCurves())};
        case 'S': return std::pair{C::SURFACE_CUT_SCREEN, 0};
        case 9:
        case 0xff09:
            if (!draft.CuttingCurves()) {
                return {};
            }
            [[fallthrough]];
        case 'E':    return std::pair{C::SURFACE_CUT_EXTEND, 0};
        case 8:
        case 0xff08:
        case 127:
        case 0xffff: return std::pair{C::SURFACE_CUT_REMOVE, 0};
        case 'X':
        case 'Y':
        case 'Z':    return std::pair{C::SURFACE_AXIS, int(k - 'X')};
        }
    }
    if (!draft.ShortcutNumbers() || draft.InBoolean()) {
        return {};
    }
    const bool fileModifier = ctrl || (key.super_ && !key.control_ && !key.alt_);
    if (fileModifier && k == 'O') {
        return std::pair{key.shift_ ? C::IMPORT_MODEL : C::PROJECT_OPEN, 0};
    }
    if (fileModifier && key.shift_ && k == 'E') {
        return std::pair{C::SURFACE_EXPORT, 0};
    }
    if (ctrl && key.shift_ && (k == '=' || k == '+' || k == 0xffbd)) {
        return std::pair{C::SURFACE_ADJACENT, 0};
    }
    if (plain && !key.shift_ && k == 'O' && !draft.Selected())
        return std::pair{C::SURFACE_TOOL, int(SurfaceTool::OFFSET_CURVE)};
    if (!key.shift_ && k == 'J') {
        if (plain && !draft.curve_group_.empty())
            return std::pair{C::SURFACE_TOOL, int(SurfaceTool::JOIN_CURVES)};
        if (alt && draft.curve_ && draft.curve_->can_unjoin_)
            return std::pair{C::SURFACE_TOOL, int(SurfaceTool::UNJOIN_CURVE)};
    }
    if (alt && !key.shift_ && k == 'A') {
        return std::pair{C::SURFACE_INVERT, 0};
    }
    if (alt && !key.shift_ && k == 'X') {
        return std::pair{C::SURFACE_TOOL, int(SurfaceTool::MIRROR)};
    }
    if (k == 'H') {
        if (plain) {
            return std::pair{C::SURFACE_HIDE, int(key.shift_ ? H::OTHERS : H::SELECTED)};
        }
        if (!key.shift_ && (alt || ctrl)) {
            return std::pair{C::SURFACE_HIDE, int(alt ? H::ALL_VISIBLE : H::INVERT)};
        }
    }
    if ((plain || alt) && !key.shift_ && k == '.') {
        return std::pair{C::SURFACE_ISOLATE, int(alt)};
    }
    if (!plain) {
        return {};
    }
    if (key.shift_) {
        if (k == 'S' && draft.curve_ && draft.curve_->clamped_ && draft.curve_->degree_ < 16)
            return std::pair{C::SURFACE_TOOL, int(SurfaceTool::DEGREE_U)};
        if (k == 'R') {
            return std::pair{C::SURFACE_REPEAT, 0};
        }
        // Physical Shift+number can arrive as either the number or shifted punctuation.
        constexpr std::string_view symbols = "!@#$";
        auto                       i       = k < 128 ? symbols.find(char(k)) : symbols.npos;
        if (i != symbols.npos) {
            return std::pair{C::SURFACE_TOGGLE, int(i + 1)};
        }
        if (k >= '1' && k <= '4' && SurfaceKeypad(key) < 0) {
            return std::pair{C::SURFACE_TOGGLE, int(k - '0')};
        }
    }
    if (BodySelection(draft) && draft.op_.ids_.size() == 1 &&
        ((!key.shift_ && k == 'X') || k == 8 || k == 0xff08 || k == 127 || k == 0xffff)) {
        return std::pair{C::SURFACE_TOOL, int(SurfaceTool::DELETE_PIECE)};
    }
    return {};
}

inline std::vector<uint32_t> SurfaceSelectionIds(
    const SurfaceModel& model,
    const SurfaceDraft& draft,
    Command             action,
    int                 subset = 0) {
    using C                  = Command;
    using D                  = SurfaceDomain;
    const auto&           op = draft.op_;
    std::vector<uint32_t> result;
    if (action == C::SURFACE_ALL) {
        for (uint32_t id = 0; id < model.pieces_.size(); ++id) {
            const bool solid = model.pieces_[id].kind_ == SurfaceKind::SOLID;
            if (!draft.Hidden(id) && (!subset || subset == (solid ? 1 : 2))) {
                result.push_back(id);
            }
        }
        return result;
    }
    if (op.ids_.empty() || op.piece_ >= model.pieces_.size() || op.plane_ || op.FromCurve() ||
        op.CurveEdit()) {
        return {};
    }
    if (action == C::SURFACE_ADJACENT && op.domain_ == D::FACE) {
        auto perimeter    = op;
        perimeter.ids_    = ConvertSurfaceSelection(model, op, D::EDGE);
        perimeter.domain_ = D::EDGE;
        result            = ConvertSurfaceSelection(model, perimeter, D::FACE);
        result.insert(result.end(), op.ids_.begin(), op.ids_.end());
        std::ranges::sort(result);
        result.erase(std::unique(result.begin(), result.end()), result.end());
    } else if (action == C::SURFACE_INVERT) {
        const auto& piece = model.pieces_[op.piece_];
        size_t      count = 0;
        switch (op.domain_) {
        case D::BODY:  count = model.pieces_.size(); break;
        case D::FACE:  count = piece.faces_; break;
        case D::EDGE:  count = piece.edges_.size(); break;
        case D::POINT: count = piece.points_.size(); break;
        default:       return {};
        }
        std::vector<bool> chosen(count);
        for (auto id : op.ids_) {
            if (id < count) {
                chosen[id] = true;
            }
        }
        for (uint32_t id = 0; id < count; ++id) {
            if (op.domain_ == D::EDGE && !piece.PickableEdge(id)) continue;
            if (!chosen[id] && (op.domain_ != D::BODY || !draft.Hidden(id))) {
                result.push_back(id);
            }
        }
    }
    return result;
}
}
#endif
