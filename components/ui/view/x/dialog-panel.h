/**
 * @file dialog-panel.h
 * @brief Internal shared layout and keyboard behavior for stock decision windows.
 */
#ifndef NXR_UI_VIEW_X_DIALOG_PANEL_H
#define NXR_UI_VIEW_X_DIALOG_PANEL_H

#include "dialog-theme.h"
#include "backend/window.h"
#include "view/attr/theme-session.h"
#include "view/base/element-group.h"
#include "view/controller/basic/button.h"
#include "view/controller/container/scroll-view.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail {

/** One independent content tree. A caller-supplied theme stays entirely under caller control. */
struct DialogPanel {
    std::shared_ptr<ElementGroup> root_;
    std::shared_ptr<ThemeSession> session_;
    std::shared_ptr<Button> initial_;
    int width_ = 0;
    int height_ = 0;

    void InitializeTheme(WindowAppearance appearance, bool destructive = false) {
        Theme theme;
        InstallDialogTheme(theme, appearance);
        if (destructive) {
            // Bind the destructive style at construction so a palette refresh cannot turn it blue.
            theme.SetStyle("DialogPrimary", {
                {"font-weight", "600"}, {"button-color", "#C83040"}, {"text-color", "#FFFFFF"},
                {"border-color", "#AD2534"}, {"hover-border-color", "#AD2534"},
                {"focus-ring-color", "#FFFFFF"}, {"pressed-color", "#AE2231"},
                {"hover-background", "#D72E40"}
            }, "DialogButton");
        }
        session_ = std::make_shared<ThemeSession>(std::move(theme));
    }

    /** Measure wrapped actions before bounding the scrollable body. */
    void Measure(int width, int preferred, int limit, int bodyPadding) {
        width_ = width;
        root_->Layout(SkSize::Make(width, preferred));
        const auto actions = root_->FindViewById("actions")->GetBounds();
        const auto copy = root_->FindViewById("copy")->GetBounds();
        const auto needed = static_cast<int>(std::ceil(copy.height() + actions.height())) + bodyPadding;
        height_ = std::clamp(needed, preferred, std::max(preferred, limit));
        root_->Layout(SkSize::Make(width, height_));
    }

    /** Prevent a long or wrapped row of choices from hiding the focused action. */
    void RevealOnFocus(const std::shared_ptr<Button>& button) const {
        auto scroll = std::dynamic_pointer_cast<ScrollView>(root_->FindViewById("action-scroll"));
        if (!scroll) return;
        button->AddEventListener("focus", EventPhase::TARGET,
            [weak = std::weak_ptr(scroll)](ViewEvent& event) {
                if (auto view = weak.lock()) {
                    const auto bounds = event.GetTarget().GetBounds();
                    const float top = view->GetScrollOffset();
                    const float height = view->GetBounds().height();
                    if (bounds.top() < top) view->ScrollTo(bounds.top());
                    else if (bounds.bottom() > top + height) view->ScrollTo(bounds.bottom() - height);
                }
            });
    }

    /** Escape always dismisses. A focused button handles its own Enter. */
    template<class Callback>
    void BindKeys(Callback resolve) const {
        const auto keys = [resolve](ViewEvent& event) {
            const auto* cmd = std::get_if<TextCommand>(&event.GetValue());
            if (!cmd) return;
            if (*cmd == TextCommand::ESCAPE ||
                (*cmd == TextCommand::ENTER && event.GetPhase() == EventPhase::TARGET)) {
                event.PreventDefault();
                resolve(*cmd == TextCommand::ESCAPE);
            }
        };
        root_->AddEventListener("key-command", EventPhase::CAPTURE, keys);
        root_->AddEventListener("key-command", EventPhase::TARGET, keys);
    }

    void Attach(Window& window, std::optional<bool> dark) const {
        if (session_) {
            window.SetAppearanceCallback([session = session_, dark](WindowAppearance look) {
                if (dark && !look.increased_contrast_) look.dark_ = *dark;
                Theme theme = session->GetTheme();
                SetDialogColors(theme, look);
                static_cast<void>(session->SetTheme(std::move(theme)));
            });
        }
        const auto metrics = window.GetMetrics();
        root_->Layout(SkSize::Make(
            metrics.pixel_width_ > 0 ? metrics.GetLogicalWidth() : width_,
            metrics.pixel_height_ > 0 ? metrics.GetLogicalHeight() : height_));
        static_cast<void>(initial_->RequestFocus());
    }
};

}
#endif
