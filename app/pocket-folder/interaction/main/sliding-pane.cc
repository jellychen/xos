/**
 * @file sliding-pane.cc
 * @brief Drive reversible sidebar and inspector motion from the UI display clock.
 */

#include "sliding-pane.h"
#include "desktop.h"
#include "../shared/hairline.h"
#include <components/ui/view/controller/container/sliding-pane.h>

namespace XOS::PocketFolder {

/**
 * @brief Attach a fixed-size inspector and its divider to a shared animated viewport.
 * @param desktop Session tracking the active inspector.
 * @param row Flexible content row.
 * @return Inner content panel, independent of the transition width.
 */
Panel AddInspector(Desktop& desktop, Group& row) {
    auto pane = std::make_shared<UI::SlidingPane>(281, desktop.details_);
    pane->SetAttribute("id", "inspector-pane");
    row.AddChild(pane);
    desktop.inspector_pane_ = pane;

    /*
     * Keep the label, thumbnails and actions at full width behind a moving clip.
     */
    auto frame = Box(*pane, 0, true);
    frame->SetSize("281", "100%");
    frame->SetAttribute("position", "absolute");
    frame->SetAttribute("left", "0");
    frame->SetAttribute("top", "0");
    auto line = std::make_shared<Hairline>(kRule, true);
    line->SetAttribute("height", "100%");
    frame->AddChild(line);
    auto slot = Box(*frame);
    slot->SetSize("280", "100%");
    slot->SetBackground(kCanvas);
    return slot;
}

/**
 * @brief Toggle navigation without reconstructing the page or its scroll views.
 */
void Desktop::ToggleSidebar() {
    if (auto pane = sidebar_pane_.lock()) {
        sidebar_ = !sidebar_;
        pane->Show(sidebar_, Motion());
    }
}

/**
 * @brief Synchronize the detail toggle, close buttons and keyboard shortcut.
 */
void Desktop::ToggleDetails() {
    details_ = !details_;
    if (auto button = details_button_.lock()) {
        button->SetAttribute("button-color", details_ ? "#262626" : "#181818");
        button->SetPhysicalBorder(1, details_ ? 0xff373737 : SK_ColorTRANSPARENT);
    }
    if (auto pane = inspector_pane_.lock()) {
        pane->Show(details_, Motion());
    }
}

}  // namespace XOS::PocketFolder
