/**
 * @file v.cc
 * @brief Build the dashboard's localized camera and selection menu.
 */

#include "v.h"
#include "../../button/v.h"
#include "app/sr3d/event/action.h"
#include "app/sr3d/event/camera.h"
#include "app/sr3d/model/topology.h"
#include "components/ui/view/x/popup.h"

#include <iostream>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep each command on the same route as its corresponding workspace control.
 * @param anchor Visible dashboard owning the menu.
 * @param point Position relative to the dashboard.
 * @param events Owner of the command channel, borrowed until the menu opens.
 * @param actions Selection capabilities for this dashboard.
 * @param animate Enable short transitions unless reduced motion is active.
 */
void ShowDashboardMenu(
    UI::Element&                         anchor,
    SkPoint                              point,
    const std::shared_ptr<WindowEvents>& events,
    const ViewportActions&               actions,
    bool                                 animate) {
    constexpr float kRowHeight = 30;
    constexpr float kPadding   = 6;
    const bool      cameraOnly = actions.selected_ && !actions.clearable_;
    const float     height     = 2 * kPadding + (cameraOnly ? 2 : 4) * kRowHeight;
    /*
     * Close before dispatch since selection commands can replace the input layer.
     * The popup may outlive the window that opened it.
     */
    const auto row = [owner = anchor.weak_from_this(), kRowHeight](
                         Key id, Key title, Key icon, Click action) {
        return Button(
                   title,
                   [owner, action] {
                       if (const auto view = owner.lock()) {
                           UI::Popup::Close(*view);
                           action();
                       }
                   },
                   icon)
            .Id(std::string(id))
            .Height(kRowHeight)
            .IconGap(9)
            .Attr("text-align", "left")
            .Attr("hover-background", kRowHover)
            .Attr("focus-background", kRowHover)
            .Attr("pressed-background", Tone("#2268c8", "#d7e8ff"))
            .Attr("hover-border-color", "transparent")
            .Attr("pressed-border-color", "transparent")
            .Attr("focus-ring-width", 0);
    };
    const auto focus = Bind(ActionPublisher(events), Command::VIEW_FRAME, 0);
    const auto reset = [weak = std::weak_ptr<WindowEvents>(events)] {
        if (const auto channel = weak.lock()) {
            channel->Publish(CameraEdit{CameraEdit::Kind::RESET});
        }
    };
    const auto send   = ActionPublisher(events);
    const auto clear  = Bind(send, actions.parts_ ? Command::MESH_CLEAR : Command::DESELECT_ALL);
    const auto remove = actions.parts_ ? Bind(send, Command::MESH_ACTION, int(MeshAction::REMOVE))
                                       : Bind(send, Command::DELETE_SELECTED);
    auto       menu =
        Build::Column()
            .Id("dashboard-menu")
            .Height(height)
            .Padding(kPadding)
            .Background(Tone("#262628", "#ffffff"))
            .Radius(10)
            .Attr("clip-to-outline", true)
            .Attr("box-shadow", "inset 0 0 0 1px #2effffff, inset 0 1px 0 #27ffffff")
            .Children(
                row("frame-selection", "@frameSelection", "focus", focus).Enabled(actions.selected_),
                row("reset-camera", "@resetCamera", "rotate-ccw", reset));
    if (!cameraOnly) {
        menu.Children(
            row("deselect-all", "@deselectAll", "deselect-all", clear).Enabled(actions.clearable_),
            row("delete-selected", "@meshDelete", "edit-delete", remove).Enabled(actions.removable_));
    }
    std::string error;
    auto        panel = UI::BuildLayout(menu, {}, error);
    if (!panel) {
        std::cerr << "Sr3D dashboard menu: " << error << '\n';
        return;
    }
    /*
     * Measure the widest localized command including its icon and padding.
     * The column stretches all hit targets to the same width.
     */
    panel->Layout(SkSize::Make(YGUndefined, height));
    const auto size = SkSize::Make(panel->GetBounds().width(), height);
    if (UI::Popup::OpenToolWindow(anchor, panel, size, point, false, UI::RenderMode::GPU, 3) &&
        animate) {
        UI::Popup::AnimateContent(*panel);
    }
}

}
