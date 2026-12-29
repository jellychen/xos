/**
 * @file window-controls.h
 * @brief Bind the caption strip to the active window policy.
 */
#pragma once

#include "caption-button.h"
#include "view/base/element-group.h"

#include <cmath>
#include <string>

namespace XOS::UI {

// AppKit owns the leading buttons. On Windows and client-decorated Linux
// windows the trailing slot follows the current window manager policy.
class WindowControls {
public:
    /** @brief Configure this strip before attachment or resize its existing buttons in place. */
    bool SetLayout(const CaptionButtonLayout& layout) {
        if (!layout.IsValid()) return false;
        layout_ = layout;
        if (slot_) ApplyLayout();
        return true;
    }

    /** @brief Return the current dimensions for adjacent tools and absolute layouts. */
    [[nodiscard]] const CaptionButtonLayout& GetLayout() const noexcept { return layout_; }

    /** @brief Bind named frame-controls and optional native-inset slots in a layout tree. */
    void Attach(const std::shared_ptr<ElementGroup>& root) {
        if (!root || slot_) return;
        AttachTo(std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("frame-controls")),
                 root->FindViewById("native-inset"));
    }

    /** @brief Install actions directly into an empty group without requiring layout IDs. */
    void AttachTo(const std::shared_ptr<ElementGroup>& slot, const std::shared_ptr<Element>& leading = {}) {
        if (!slot || slot_) return;
        slot_ = slot;
        leading_ = leading;
        // Disabled children may be skipped by hit testing. Keep the entire
        // button strip out of the draggable caption, including those gaps.
        slot_->SetWindowDrag(false);
        slot_->SetAttribute("flex-direction", "row");
        slot_->SetAttribute("flex-shrink", "0");
        using Glyph = CaptionButton::Glyph;
        minimize_ = std::make_shared<CaptionButton>(Glyph::Minimize, "minimize", "Minimize");
        maximize_ = std::make_shared<CaptionButton>(Glyph::Zoom, "toggle-maximize", "Maximize");
        close_ = std::make_shared<CaptionButton>(Glyph::Close, "close", "Close");
        ApplyLayout();
        for (const auto& button : {minimize_, maximize_, close_}) {
            static_cast<void>(slot_->AddChild(button));
        }
    }

    /** @brief Access a bound action for localization or custom event dispatch. */
    [[nodiscard]] std::shared_ptr<CaptionButton> GetButton(CaptionButton::Glyph glyph) const noexcept {
        switch (glyph) {
            case CaptionButton::Glyph::Minimize: return minimize_;
            case CaptionButton::Glyph::Zoom:     return maximize_;
            case CaptionButton::Glyph::Close:    return close_;
        }
        return {};
    }

    /**
     * @brief Reflect the platform's current caption policy and appearance.
     * @param window Owner of this control group.
     * @param dark Whether the title bar uses a dark fill.
     * @param frameless True for a manually decorated borderless surface.
     */
    void Sync(const Window& window, bool dark, bool frameless = false) {
        if (!slot_) return;
        const bool client = frameless || window.GetAppearance().client_title_bar_required_;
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
    void ApplyLayout() {
        slot_->SetAttribute("gap", std::to_string(layout_.gap_));
        slot_->SetSize({layout_.StripWidth(), layout_.height_});
        for (const auto& button : {minimize_, maximize_, close_}) {
            button->ApplyLayout(layout_);
        }
    }

    CaptionButtonLayout layout_;
    std::shared_ptr<ElementGroup> slot_;
    std::shared_ptr<Element> leading_;
    std::shared_ptr<CaptionButton> minimize_, maximize_, close_;
    float inset_ = -1;
    bool custom_ = false;
};

}
