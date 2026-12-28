/** @file navigation.h
 * @brief Preserve the number row for selection, and the keypad for view navigation or dimensions.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_NAVIGATION_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_NAVIGATION_H
#include "m.h"
#include "app/sr3d/event/command.h"
#include "components/ui/backend/key-event.h"
#include <optional>
#include <utility>

namespace XOS::Sr3d::Detail {
// The native secondary click may arrive as a context event or as the end of
// a short orbit gesture. Both routes must act on the same topmost tool.
inline std::optional<Command> SurfaceContext(const SurfaceDraft& draft) {
    if (draft.finder_) {
        return Command::SURFACE_FIND;
    }
    if (draft.more_) {
        return Command::SURFACE_MORE;
    }
    if (draft.InCut() && !draft.candidate_ && !draft.running_) {
        return Command::SURFACE_CANCEL;
    }
    if (draft.PickingExtrusion()) return Command::SURFACE_EXTRUDE_PICK;
    if (draft.picking_extrude_targets_) {
        return Command::SURFACE_BOOL_ROLE;
    }
    if (draft.pending_ || draft.matching_ || (draft.PointStroke() &&
            draft.op_.path_.size() < (CircularTool(draft.op_.tool_) ? CircularClicks(draft.op_.tool_) : 2))) {
        return Command::SURFACE_CANCEL;
    }
    if (draft.Active()) {
        return Command::SURFACE_ACCEPT;
    }
    return {};
}

// Preview results can arrive between pointer down and up. A different operation,
// mode change or commit must still replace its controls and navigation policy.
inline bool SurfacePreviewArrived(const SurfaceDraft& before, const SurfaceDraft& after) {
    auto requested = before.op_;
    if (before.dragging_ && before.drag_limit_ && after.candidate_ && after.dragging_)
        before.drag_limit_->Apply(requested, before.drag_limit_->Value(after.op_));
    return before.running_ && !after.running_ && !before.accept_ && requested == after.op_ &&
           before.extrusion_ == after.extrusion_ && before.motion_ == after.motion_ &&
           before.pending_ == after.pending_ && before.curve_change_ == after.curve_change_ &&
           SurfaceContext(before) == SurfaceContext(after);
}

// XKB has dedicated keypad symbols. AppKit and Win32 forward ordinary digits
// with their native key code, so also check the symbol to exclude navigation keys.
inline int SurfaceKeypad(const UI::KeyEvent& key) {
    if (key.symbol_ >= 0xffb0 && key.symbol_ <= 0xffb9) {
        return int(key.symbol_ - 0xffb0);
    }
    if (key.symbol_ < '0' || key.symbol_ > '9') {
        return -1;
    }
    const int digit = int(key.symbol_ - '0');
#if defined(__APPLE__)
    // kVK_ANSI_Keypad0 ... kVK_ANSI_Keypad7, then a gap before 8 and 9.
    if (key.code_ == 0x52u + digit + (digit >= 8)) {
        return digit;
    }
#elif defined(_WIN32)
    constexpr unsigned scans[] = {0x52, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49};
    if (key.code_ == scans[digit]) {
        return digit;
    }
#endif
    return -1;
}

// Reserve only the CAD chords that would otherwise activate a numbered
// document tab. Command+digit and Ctrl+Tab remain window shortcuts.
inline bool SurfaceNumberChord(const UI::KeyEvent& key) {
    if (!key.control_ || key.alt_ || key.super_ || key.shift_) {
        return false;
    }
    const auto digit = SurfaceKeypad(key);
    return digit < 0 ? key.symbol_ >= '1' && key.symbol_ <= '4'
                     : digit == 1 || digit == 3 || digit == 7;
}

inline bool SurfaceMeasureKey(const UI::KeyEvent& key) {
    return key.pressed_ && key.control_ && !key.super_ && !key.alt_ && !key.shift_ &&
           (key.symbol_ == '=' || key.symbol_ == 0xffbd);
}

inline std::optional<std::pair<Command, int>>
SurfaceNavigation(const SurfaceDraft& draft, const UI::KeyEvent& key, bool perspective) {
    if (!key.pressed_ || key.super_ || key.alt_ || draft.finder_ || draft.dragging_ ||
        draft.accept_ || draft.motion_) {
        return {};
    }
    if ((key.symbol_ == '/' || key.symbol_ == 0xffaf) && !key.control_ && !key.shift_) {
        return std::pair{Command::VIEW_FRAME, 0};
    }
    if (!draft.ShortcutNumbers() || draft.InBoolean()) {
        return {};
    }
    if (key.symbol_ == ' ') {
        if (key.control_ || key.shift_) {
            return std::pair{
                Command::SURFACE_PLANE,
                int(key.control_ ? PlaneSource::CAMERA : PlaneSource::SELECTION)};
        }
        if (draft.work_.Locked()) {
            return std::pair{Command::SURFACE_NORMAL, 0};
        }
        if (draft.Selected() || draft.curve_) {
            return std::pair{Command::VIEW_FRAME, 0};
        }
        return {};
    }
    if (key.shift_) {
        return {};
    }
    const int sign = key.control_ ? -1 : 1;
    switch (SurfaceKeypad(key)) {
    case 1: return std::pair{Command::VIEW_DIRECTION, -2 * sign};
    case 3: return std::pair{Command::VIEW_DIRECTION, sign};
    case 7: return std::pair{Command::VIEW_DIRECTION, 3 * sign};
    case 5:
        if (!key.control_) {
            return std::pair{Command::PROJECTION, int(!perspective)};
        }
    }
    return {};
}
}
#endif
