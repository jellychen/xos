#pragma once

#include "backend/window.h"
#include "view/base/element-group.h"
#include "view/controller/basic/button.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <cmath>

namespace XOS::UI {

// Keep native actions, pointer capture and accessibility in Button. Draw the
// caption marks in logical pixels so they don't depend on an installed font.
class CaptionButton final : public Button {
public:
    enum class Glyph { Minimize, Zoom, Close };

    CaptionButton(Glyph glyph, const char* action, const char* label) : glyph_(glyph) {
        SetAttribute("accessibility-label", label);
        SetAttribute("window-action", action);
        SetAttribute("window-drag", "false");
        SetAttribute("padding-horizontal", "0");
        SetAttribute("padding-vertical", "0");
        SetAttribute("min-width", "0");
        SetAttribute("button-color", "transparent");
        SetFocusable(false);
        SetCornerRadius(0);
        static_cast<void>(SetSize({46, 34}));
        Update(false, false);
    }

    void Update(bool dark, bool maximized) {
        if (dark_ != dark) {
            dark_ = dark;
            const bool close = glyph_ == Glyph::Close;
            SetAttribute("hover-background", close ? "#C42B1C" : dark ? "#18FFFFFF" : "#10000000");
            SetAttribute("pressed-color", close ? "#A92116" : dark ? "#28FFFFFF" : "#20000000");
            InvalidateAppearance();
        }
        if (glyph_ == Glyph::Zoom && restore_ != maximized) {
            restore_ = maximized;
            SetAttribute("accessibility-label", restore_ ? "Restore" : "Maximize");
            InvalidateAppearance();
        }
    }

protected:
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        Button::OnDraw(canvas, bounds);
        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(1.05f);
        const bool highlight = IsEnabled() && glyph_ == Glyph::Close &&
                               (GetState() == ElementState::HOVER || GetState() == ElementState::PRESSED);
        pen.setColor(highlight || dark_ ? SK_ColorWHITE : SkColorSetRGB(34, 39, 47));
        if (!IsEnabled()) pen.setAlphaf(.32f);
        const float x = bounds.centerX(), y = bounds.centerY();
        if (glyph_ == Glyph::Minimize) {
            canvas.drawLine(x - 5, y, x + 5, y, pen);
        } else if (glyph_ == Glyph::Close) {
            canvas.drawLine(x - 4.5f, y - 4.5f, x + 4.5f, y + 4.5f, pen);
            canvas.drawLine(x - 4.5f, y + 4.5f, x + 4.5f, y - 4.5f, pen);
        } else if (restore_) {
            canvas.save();
            canvas.clipRect(SkRect::MakeXYWH(x - 5, y - 3, 8, 8), SkClipOp::kDifference, true);
            canvas.drawRoundRect(SkRect::MakeXYWH(x - 3, y - 5, 8, 8), 1, 1, pen);
            canvas.restore();
            canvas.drawRoundRect(SkRect::MakeXYWH(x - 5, y - 3, 8, 8), 1, 1, pen);
        } else {
            canvas.drawRoundRect(SkRect::MakeXYWH(x - 4.5f, y - 4.5f, 9, 9), 1, 1, pen);
        }
    }

private:
    Glyph glyph_;
    bool dark_ = true;
    bool restore_ = false;
};

// AppKit owns the leading buttons. On Windows and client-decorated Linux
// windows the trailing slot follows the current window manager policy.
class WindowControls {
public:
    void Attach(const std::shared_ptr<ElementGroup>& root) {
        if (!root || slot_) return;
        slot_ = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("frame-controls"));
        leading_ = root->FindViewById("native-inset");
        if (!slot_) return;
        // Disabled children may be skipped by hit testing. Keep the entire
        // button strip out of the draggable caption, including those gaps.
        slot_->SetWindowDrag(false);
        using Glyph = CaptionButton::Glyph;
        minimize_ = std::make_shared<CaptionButton>(Glyph::Minimize, "minimize", "Minimize");
        maximize_ = std::make_shared<CaptionButton>(Glyph::Zoom, "toggle-maximize", "Maximize");
        close_ = std::make_shared<CaptionButton>(Glyph::Close, "close", "Close");
        for (const auto& button : {minimize_, maximize_, close_}) {
            static_cast<void>(slot_->AddChild(button));
        }
    }

    void Sync(const Window& window, bool dark) {
        if (!slot_) return;
        const bool client = window.GetAppearance().client_title_bar_required_;
        const bool minimize = window.AllowsFrameAction(WindowFrameAction::MINIMIZE);
        const bool maximize = window.AllowsFrameAction(WindowFrameAction::MAXIMIZE);
        const bool close = window.AllowsFrameAction(WindowFrameAction::CLOSE);
        const bool custom = client && window.HasCaptionButtons();
        const auto inset = client || !leading_ || !window.HasCaptionButtons()
                               ? 0.f : std::ceil(window.GetTitleBarButtonsBounds().right());
        minimize_->SetEnabled(minimize);
        maximize_->SetEnabled(maximize);
        close_->SetEnabled(close);
        if (custom != custom_ || inset != inset_) {
            custom_ = custom;
            inset_ = inset;
            slot_->SetVisible(custom);
            if (leading_) {
                leading_->SetVisible(inset > 0);
                if (inset > 0) static_cast<void>(leading_->SetSize({inset, 24}));
            }
        }
        if (custom) {
            const bool maximized = window.IsWindowMaximized();
            minimize_->Update(dark, maximized);
            maximize_->Update(dark, maximized);
            close_->Update(dark, maximized);
        }
    }

private:
    std::shared_ptr<ElementGroup> slot_;
    std::shared_ptr<Element> leading_;
    std::shared_ptr<CaptionButton> minimize_, maximize_, close_;
    float inset_ = -1;
    bool custom_ = false;
};

}
