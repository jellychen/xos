/**
 * @file browser.cc
 * @brief Align browser controls and version rows in both inspectors.
 */

#include "../shared/browser.h"
#include "../shared/workspace-art.h"
#include "../shared/version-rail.h"
#include "../shared/hairline.h"
#include "../shared/motion.h"

#include <algorithm>
#include <cmath>

namespace XOS::PocketFolder {

/**
 * @brief Match native option windows to the desktop palette and motion preference.
 * @param choice Anchored selection control.
 * @param motion Whether to animate list entrance.
 * @param width Minimum width of the option list, in logical pixels.
 */
void ChoiceStyle(UI::ComboBox& choice, bool motion, int width) {
    Style(
        choice,
        {
            {  "popup-background",             "#282828"},
            {  "popup-text-color",             "#e8e8e8"},
            {"popup-border-color",             "#424242"},
            {   "popup-highlight",             "#294463"},
            { "popup-hover-color",             "#383838"},
            { "popup-check-color",             "#94c7ff"},
            {  "popup-row-height",                  "30"},
            {       "popup-width", std::to_string(width)},
            {         "popup-gap",                   "4"},
            {   "indicator-color",             "#aaaaaa"}
    });
    choice.SetPopupAnimationEnabled(motion);
}

/**
 * @brief Switch workspace without carrying over a previous revision, filter or file path.
 * @param desktop Active session.
 * @param title Page heading row.
 * @param id Page-specific control identifier.
 */
void SpacePicker(Desktop& desktop, Group& title, const char* id) {
    auto       current = std::find(desktop.names_.begin(), desktop.names_.end(), desktop.selected_);
    const auto position = static_cast<std::size_t>(current - desktop.names_.begin());
    auto       picker   = Box(title, 1, true);
    Style(
        *picker,
        {
            {           "width",            "132"},
            {          "height",             "32"},
            {   "corner-radius",              "7"},
            {    "padding-left",              "9"},
            {"hover-background",        "#353535"},
            {      "transition", "110ms ease-out"}
    });
    picker->SetPhysicalBorder(1, 0xff414141);
    picker->SetBackground(kControl);
    WorkspaceArt(*picker, desktop.disk_->Color(desktop.selected_), 24);
    auto choice = std::make_shared<UI::ComboBox>();
    Style(
        *choice,
        {
            {                 "id",             id},
            {             "height",           "32"},
            {          "font-size",           "13"},
            {       "button-color",    "#00000000"},
            {   "hover-background",    "#00000000"},
            {      "corner-radius",            "7"},
            {         "text-color",      "#dadada"},
            {"accessibility-label", Text("spaces")}
    });
    Grow(*choice);
    ChoiceStyle(*choice, desktop.Motion(), 216);
    choice->SetItems(desktop.names_);
    choice->SetSelectedIndex(position);
    choice->SetOnSelectionChanged([&desktop](std::optional<std::size_t> index) {
        if (!index || *index >= desktop.names_.size() ||
            desktop.selected_ == desktop.names_[*index]) {
            return;
        }
        desktop.selected_ = desktop.names_[*index];
        desktop.history_query_.clear();
        desktop.revision_ = 0;
        desktop.version_  = 0;
        desktop.folder_   = "/";
        desktop.file_query_.clear();
        desktop.Refresh();
    });
    picker->AddChild(choice);
}

/**
 * @brief Build the shared animated view switch for workspaces and directories.
 * @param desktop Active desktop.
 * @param title Parent toolbar.
 */
void BrowserModes(Desktop& desktop, Group& title) {
    auto modes = Box(title, 2, true);
    Style(
        *modes,
        {
            {      "padding", "2"},
            {"corner-radius", "8"}
    });
    modes->SetBackground(0xff141414);
    /*
     * A listing can finish or a second click can arrive during the slide.
     * Preserve its current position before the previous tree is released.
     */
    constexpr float stride   = 35;
    const auto      previous = desktop.mode_indicator_.lock();
    const bool      continuous =
        previous && desktop.Motion() && desktop.rendered_ && desktop.last_page_ == desktop.page_;
    const float origin =
        continuous ? (desktop.last_grid_ ? stride : 0.f) + previous->GetTransform().getTranslateX()
                   : (desktop.grid_ ? stride : 0.f);
    const float offset      = origin - (desktop.grid_ ? stride : 0.f);
    auto        selector    = Box(*modes);
    desktop.mode_indicator_ = selector;
    Style(
        *selector,
        {
            {     "position",                 "absolute"},
            {         "left", desktop.grid_ ? "37" : "2"},
            {          "top",                        "2"},
            {        "width",                       "33"},
            {       "height",                       "27"},
            {"corner-radius",                        "6"}
    });
    selector->SetAttribute("id", "view-indicator");
    selector->SetBackground(0xff373737);
    selector->SetPhysicalBorder(1, 0xff424242);
    if (std::abs(offset) > .01f) {
        SlideMode(*selector, offset);
    }
    for (const bool grid : {false, true}) {
        auto mode = Act(
            *modes,
            "",
            [&desktop, grid] {
                if (desktop.grid_ == grid) {
                    return;
                }
                desktop.grid_ = grid;
                desktop.Refresh();
            },
            kSidebar,
            grid ? "LayoutGrid" : "List");
        mode->SetAttribute("id", grid ? "view-grid" : "view-list");
        /*
         * Avoid flashing a second light surface under the pointer while the actual
         * selection slides in. Hover and press feedback stay below the pill luminance.
         */
        mode->SetAttribute("hover-background", desktop.grid_ == grid ? "#00000000" : "#09ffffff");
        mode->SetAttribute("pressed-color", "#0dffffff");
        Style(
            *mode,
            {
                {              "width",                                 "33"},
                {             "height",                                 "27"},
                {            "padding",                                  "4"},
                {          "icon-size",                                 "15"},
                {      "corner-radius",                                  "6"},
                {"accessibility-label", Text(grid ? "gridView" : "listView")}
        });
    }
}

/**
 * @brief Append one retained revision with an aligned connector, title and time.
 * @param parent Timeline content.
 * @param item Snapshot at this position.
 * @param i Zero-based index.
 * @param count Visible number of events.
 * @param baseline Whether this save is the current workspace base.
 * @return Event row ready for its caller-specific activation action.
 */
Panel RevisionRow(
    Group&                  parent,
    const Strata::Snapshot& item,
    std::size_t             i,
    std::size_t             count,
    bool                    baseline) {
    const bool live  = item.version_ == 0;
    const auto ink   = VersionInk(item.version_);
    auto       event = Box(parent, 5, true);
    auto       rail  = Box(*event);
    Style(
        *rail,
        {
            { "width", "15"},
            {"height", "48"}
    });
    if (count > 1) {
        auto spine = std::make_shared<Hairline>(SkColorSetA(ink, 115), true, live);
        Style(
            *spine,
            {
                {"position",                  "absolute"},
                {    "left",                         "7"},
                {     "top",         i == 0 ? "16" : "0"},
                {  "bottom", i + 1 == count ? "32" : "0"}
        });
        rail->AddChild(spine);
    }
    if (baseline) {
        auto halo = Box(*rail);
        Style(
            *halo,
            {
                {     "position", "absolute"},
                {         "left",      "0.5"},
                {          "top",        "9"},
                {        "width",       "14"},
                {       "height",       "14"},
                {"corner-radius",        "7"}
        });
        halo->SetBackground(SkColorSetA(ink, 56));
    }
    auto pin = Box(*rail);
    pin->SetAttribute("margin-top", "11.5");
    pin->SetAttribute("margin-left", "3");
    pin->SetSize(SkSize::Make(9, 9));
    pin->SetCornerRadius(4.5f);
    pin->SetBackground(baseline ? ink : kCanvas);
    pin->SetBorder(1.8f, ink);
    auto text = Box(*event, 1);
    Grow(*text);
    Line(
        *text,
        item.label_.empty() ? Text("saved") : item.label_,
        13,
        live || baseline ? ink : 0xffd8d8d8);
    Line(
        *text,
        live ? item.message_ : "v" + std::to_string(item.version_) + "    " + ShortDate(item.time_),
        11.5f,
        kQuiet);
    Art(*event, "icons/ChevronRight.svg", 14);
    Style(
        *event,
        {
            {     "corner-radius",  "7"},
            {"padding-horizontal",  "4"},
            {            "height", "48"}
    });

    return event;
}

}  // namespace XOS::PocketFolder
