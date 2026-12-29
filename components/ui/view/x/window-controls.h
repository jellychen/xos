/**
 * @file window-controls.h
 * @brief Bind the caption strip to the active window policy.
 */

#ifndef XOS_UI_VIEW_X_WINDOW_CONTROLS_H
#define XOS_UI_VIEW_X_WINDOW_CONTROLS_H

#include "caption-button.h"
#include "../base/element-group.h"

#include <cmath>
#include <string>

namespace XOS::UI {

/**
 * @brief AppKit owns the leading buttons. On Windows and client-decorated Linux
 * windows the trailing slot follows the current window manager policy.
 */
class WindowControls {
public:

    /**
     * @brief Configure this strip before attachment or resize its existing buttons in place.
     * @param layout Layout for layout.
     * @return True if the change to layout was accepted.
     */
    bool SetLayout(const CaptionButtonLayout& layout) {
        if (!layout.IsValid()) {
            return false;
        }
        layout_ = layout;
        if (slot_) {
            ApplyLayout();
        }
        return true;
    }

    /**
     * @brief Return the current dimensions for adjacent tools and absolute layouts.
     * @return The current layout.
     */
    [[nodiscard]] const CaptionButtonLayout& GetLayout() const noexcept {
        return layout_;
    }

    /**
     * @brief Bind named frame-controls and optional native-inset slots in a layout tree.
     * @param root Root of the hierarchy.
     */
    void Attach(const std::shared_ptr<ElementGroup>& root) {
        if (!root || slot_) {
            return;
        }
        AttachTo(
            std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("frame-controls")),
            root->FindViewById("native-inset"));
    }

    /**
     * @brief Install actions directly into an empty group without requiring layout IDs.
     * @param slot Slot within the current collection.
     * @param leading Leading.
     */
    void AttachTo(
        const std::shared_ptr<ElementGroup>& slot,
        const std::shared_ptr<Element>&      leading = {}) {
        if (!slot || slot_) {
            return;
        }
        slot_    = slot;
        leading_ = leading;

        /*
         * Disabled children may be skipped by hit testing. Keep the entire
         * button strip out of the draggable caption, including those gaps.
         */
        slot_->SetWindowDrag(false);
        slot_->SetAttribute("flex-direction", "row");
        slot_->SetAttribute("flex-shrink", "0");
        using Glyph = CaptionButton::Glyph;
        minimize_   = std::make_shared<CaptionButton>(Glyph::MINIMIZE, "minimize", "Minimize");
        maximize_   = std::make_shared<CaptionButton>(Glyph::ZOOM, "toggle-maximize", "Maximize");
        close_      = std::make_shared<CaptionButton>(Glyph::CLOSE, "close", "Close");
        ApplyLayout();
        for (const auto& button : {minimize_, maximize_, close_}) {
            static_cast<void>(slot_->AddChild(button));
        }
    }

    /**
     * @brief Access a bound action for localization or custom event dispatch.
     * @param glyph Vector symbol to draw.
     * @return Shared caption button, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<CaptionButton> GetButton(
        CaptionButton::Glyph glyph) const noexcept {
        switch (glyph) {
        case CaptionButton::Glyph::MINIMIZE: return minimize_;
        case CaptionButton::Glyph::ZOOM:     return maximize_;
        case CaptionButton::Glyph::CLOSE:    return close_;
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
        if (!slot_) {
            return;
        }
        const bool client   = frameless || window.GetAppearance().client_title_bar_required_;
        const bool minimize = window.AllowsFrameAction(WindowFrameAction::MINIMIZE);
        const bool maximize = window.AllowsFrameAction(WindowFrameAction::MAXIMIZE);
        const bool close    = window.AllowsFrameAction(WindowFrameAction::CLOSE);
        const bool custom   = client && window.HasCaptionButtons();
        const auto inset    = client || !leading_ || !window.HasCaptionButtons()
                                  ? 0.f
                                  : std::ceil(window.GetTitleBarButtonsBounds().right());
        minimize_->SetEnabled(minimize);
        maximize_->SetEnabled(maximize);
        close_->SetEnabled(close);
        if (custom != custom_ || inset != inset_) {
            custom_ = custom;
            inset_  = inset;
            slot_->SetVisible(custom);
            if (leading_) {
                leading_->SetVisible(inset > 0);
                if (inset > 0) {
                    static_cast<void>(leading_->SetSize({inset, 24}));
                }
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

    /**
     * @brief Resize the existing targets and preserve their event subscriptions.
     */
    void ApplyLayout() {
        slot_->SetAttribute("gap", std::to_string(layout_.gap_));
        slot_->SetSize({layout_.StripWidth(), layout_.height_});
        for (const auto& button : {minimize_, maximize_, close_}) {
            button->ApplyLayout(layout_);
        }
    }

    /**
     * @brief Shared target dimensions, gap and glyph size in logical pixels.
     */
    CaptionButtonLayout layout_;

    /**
     * @brief Container holding the trailing controls in caption order.
     */
    std::shared_ptr<ElementGroup> slot_;

    /**
     * @brief Spacer reserving space for native controls at the leading edge.
     */
    std::shared_ptr<Element> leading_;

    /**
     * @brief Target associated with the minimize action.
     */
    std::shared_ptr<CaptionButton> minimize_;

    /**
     * @brief Target associated with maximize and restore.
     */
    std::shared_ptr<CaptionButton> maximize_;

    /**
     * @brief Target associated with closing the active surface.
     */
    std::shared_ptr<CaptionButton> close_;

    /**
     * @brief Last applied leading space in logical pixels, negative until the first
     * synchronization.
     */
    float inset_ = -1;

    /**
     * @brief Whether the client currently draws its own caption targets.
     */
    bool custom_ = false;
};

}

#endif  // XOS_UI_VIEW_X_WINDOW_CONTROLS_H
