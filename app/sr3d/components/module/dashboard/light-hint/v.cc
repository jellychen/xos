/**
 * @file v.cc
 * @brief Draw a precise readout without rebuilding the workspace on pointer moves.
 */

#include "v.h"
#include "../light-source.h"
#include "../../base/light-label.h"
#include "common/format/format.h"
#include "include/core/SkCanvas.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {
using Kind = Nerion::LightGrip::Kind;

/**
 * @brief Format the actual committed units used in the sidebar.
 * @param hit Snapshot of the live lamp.
 * @param title Localized scene name or an empty value during initial presentation.
 * @return Localized operation and value.
 */
std::string Caption(const LightFeedback& hit, Key title) {
    const auto& lamp = hit.lamp_;
    switch (hit.grip_.kind_) {
    case Kind::POSITION: {
        if (hit.dragging_) {
            const auto p = LightUnits::Source(lamp).position_;
            return Common::Format("X {:.1f}   Y {:.1f}   Z {:.1f} mm", p.x_, p.y_, p.z_);
        }
        using Handle = Nerion::ControlHandle;
        if (hit.handle_ == Handle::MOVE_SCREEN) {
            return Translate("@lampScreen");
        }
        if (hit.handle_ >= Handle::MOVE_X && hit.handle_ <= Handle::MOVE_XY) {
            constexpr std::array axes{"X", "Y", "Z", "YZ", "XZ", "XY"};
            return Translate("@position") + "  ·  " + axes[int(hit.handle_) - int(Handle::MOVE_X)];
        }
        const auto action = !hit.selected_     ? "@select"
                            : hit.grip_.proxy_ ? "@frameSelection"
                                               : "@moveLamp";
        const auto name   = title.empty() ? LampName(lamp.kind_, hit.index_) : std::string(title);
        return name + "  ·  " + Translate(action);
    }
    case Kind::AIM:
        return hit.dragging_ ? Common::Format(
                                   "{}   {:.1f}°   {:.1f}°",
                                   Translate("@lightDirection"),
                                   lamp.azimuth_,
                                   lamp.elevation_)
                             : Translate("@aimLamp");
    case Kind::CONE:   return Common::Format("{}   {}°", Translate("@lightCone"), lamp.angle_);
    case Kind::WIDTH:  return Common::Format("{}   {} mm", Translate("@width"), lamp.width_);
    case Kind::HEIGHT: return Common::Format("{}   {} mm", Translate("@height"), lamp.height_);
    case Kind::ENERGY: return Common::Format("{}   {}%", Translate("@lightEnergy"), lamp.energy_);
    }
    return {};
}
}

/** @brief Keep position changes out of the containing layout. */
LightHint::LightHint() {
    SetSize("100%", "100%");
    SetAttribute("position", "absolute");
    SetAttribute("wrap", "false");
    SetTextColor(0xfff7f7f8);
    SetFontSize(kBodySize);
}

/**
 * @brief Keep only display names, without retaining meshes, materials or scene nodes.
 * @param scene Localized rows including folded branches.
 */
void LightHint::SetNames(const SceneChanged& scene) {
    for (const auto offset : scene.light_rows_) {
        const auto& row = scene.rows_[offset];
        if (row.entry_.kind_ == SceneKind::LIGHT &&
            std::size_t(row.entry_.index_) < names_.size()) {
            names_[row.entry_.index_] = row.title_;
        }
    }
    Clear();
}

/** @brief Drop the highlight without disturbing other overlays. */
void LightHint::Clear() {
    if (active_) {
        if (const auto input = input_.lock()) {
            input->SetCursorStyle("auto");
        }
        active_ = false;
        input_.reset();
        Invalidate();
    }
}

/**
 * @brief Track the hit while leaving the camera in charge of the default cursor.
 * @param input Pointer source for hover state.
 * @param hit Projected guide under the cursor.
 * @param cursor Pointer position within the viewport.
 * @return Cursor style for the active operation.
 */
const char*
LightHint::Present(UI::Element& input, const std::optional<LightFeedback>& hit, SkPoint cursor) {
    if (!hit) {
        Clear();
        return nullptr;
    }
    const auto& grip = hit->grip_;
    input_           = input.weak_from_this();
    active_          = true;
    dragging_        = hit->dragging_;
    highlight_       = !dragging_ && hit->handle_ == Nerion::ControlHandle::NONE;
    symbol_          = highlight_ && grip.kind_ == Kind::POSITION;
    cursor_          = cursor;
    anchor_          = {grip.center_.x, grip.center_.y};
    const auto text =
        Caption(*hit, std::size_t(hit->index_) < names_.size() ? Key(names_[hit->index_]) : Key{});
    if (GetText() != text) {
        SetText(text);
    }
    Invalidate();
    if (grip.kind_ == Kind::POSITION) {
        return dragging_ ? "grabbing" : highlight_ ? "pointer" : "grab";
    }
    if (grip.kind_ == Kind::AIM) {
        return "crosshair";
    }
    return std::abs(grip.axis_.x) >= std::abs(grip.axis_.y) ? "col-resize" : "row-resize";
}

/**
 * @brief Place the value outside the hit zone and flip it near the viewport edges.
 * @param canvas Overlay canvas.
 * @param bounds Canvas extent.
 */
void LightHint::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (!active_ || bounds.width() < 60 || bounds.height() < 48) {
        return;
    }
    const auto input = input_.lock();
    if (!input || (!dragging_ && !input->GetStates().Has(UI::ElementState::HOVER))) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clipRect(bounds);
    SkPaint paint;
    paint.setAntiAlias(true);
    if (highlight_) {
        paint.setColor(0x44ffbe52);
        canvas.drawCircle(anchor_, 12, paint);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1.f);
        paint.setColor(0xffffcc79);
        canvas.drawCircle(anchor_, 12, paint);
    }
    // Anchor the symbol label outside all three plane pads. Other readouts follow the drag.
    const auto width =
        std::min({bounds.width() - 12, 390.f, std::ceil(MeasureContent().width()) + 22.f});
    const auto  point = symbol_ ? anchor_ : cursor_;
    const float gap   = symbol_ ? 44.f : 18.f;
    const float left =
        point.x() + gap + width + 6 <= bounds.width() ? point.x() + gap : point.x() - width - gap;
    const float x = std::clamp(left, 6.f, bounds.width() - width - 6.f);
    const float y = std::clamp(
        point.y() > gap + 32 ? point.y() - gap - 26 : point.y() + gap, 6.f, bounds.height() - 32);
    const auto rect = SkRect::MakeXYWH(std::round(x), std::round(y), width, 26);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(0xf0141416);
    canvas.drawRoundRect(rect, 7, 7, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1.f);
    paint.setColor(dragging_ ? 0x99ffbe52 : 0x38ffffff);
    canvas.drawRoundRect(rect.makeInset(.5f, .5f), 6.5f, 6.5f, paint);
    canvas.clipRect(rect);
    DrawText(canvas, rect.makeInset(7.f, 0.f), true);
}
}
