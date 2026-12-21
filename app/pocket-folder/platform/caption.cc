/**
 * @file caption.cc
 * @brief Client title bar and native frame actions on Windows and Linux.
 */

#include "desktop.h"
#include "../interaction/shared/view.h"

namespace XOS::PocketFolder::Platform {

/**
 * @brief Reserve the frame's 36 logical pixels in addition to the 670-point content area.
 * @param options Main window geometry and decoration flags.
 */
void ConfigureClientFrame(UI::WindowOptions& options) {
    options.custom_title_bar_ = true;
    options.draggable_ = true;
    options.height_ += 36;
    if (options.min_height_) {
        options.min_height_ += 36;
    }
}

/**
 * @brief Create a draggable caption with three separate, keyboard-operable controls.
 * @param root Vertical application container.
 * @param window Parent of the caption and its buttons.
 * @param title Active disk filename or localized application title.
 */
void ClientCaption(UI::ElementGroup& root, UI::Window& window, std::string_view title) {
    using Action = UI::WindowFrameAction;
    auto bar     = Box(root, 0, true);
    Style(
        *bar,
        {
            {          "id", "client-caption"},
            {      "height",             "36"},
            {"padding-left",             "17"},
            { "flex-shrink",              "0"}
    });
    bar->SetBackground(kCanvas);
    auto drag = Box(*bar, 8, true);
    Grow(*drag);
    drag->SetAttribute("height", "36");
    drag->SetWindowDrag(true);
    Brand(*drag, 19);
    auto caption = Line(*drag, title, 12);
    Grow(*caption);
    caption->SetWindowDrag(true);
    caption->SetAttribute("id", "caption-title");
    auto button = [&](const char* id, const char* icon, const char* size, Action action) {
        const bool close   = action == Action::CLOSE;
        auto       control = Act(
            *bar,
            "",
            [&window, action] { (void)window.PerformFrameAction(action); },
            kCanvas,
            icon);
        Style(
            *control,
            {
                {                 "id",                            id},
                {              "width",                          "46"},
                {             "height",                          "36"},
                {      "corner-radius",                           "0"},
                {"accessibility-label",    Text(close ? "close" : id)},
                {            "padding",                           "0"},
                {          "icon-size",                          size},
                {   "hover-background", close ? "#c42b39" : "#333333"},
                {      "pressed-color", close ? "#a01d2b" : "#414141"}
        });
    };
    button("captionMinimize", "Minus", "15", Action::MINIMIZE);
    button("captionMaximize", "Square", "12", Action::TOGGLE_MAXIMIZE);
    button("captionClose", "X", "16", Action::CLOSE);
}

#ifndef __APPLE__
/**
 * @brief Configure client-drawn window controls on non-Apple desktops.
 * @param options Main window client options.
 */
void Configure(UI::WindowOptions& options) {
    ConfigureClientFrame(options);
}

#endif

}  // namespace XOS::PocketFolder::Platform
