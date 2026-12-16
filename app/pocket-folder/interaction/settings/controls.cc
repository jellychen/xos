/**
 * @file controls.cc
 * @brief Composes keyboard-accessible preferences from the desktop toolkit.
 */

#include "controls.h"
#include "../shared/browser.h"

namespace XOS::PocketFolder {

/**
 * @brief Render a group title and boxed content.
 * @param list Scrollable settings.
 * @param title Localized heading key.
 * @return Attached group.
 */
Panel Category(Group& list, const char* title) {
    const bool first = list.GetChildren().empty();
    auto       label = Line(list, Text(title), 15);
    Style(
        *label,
        {
            {    "height",                "42"},
            {"margin-top", first ? "16" : "17"}
    });
    auto section = Section(list);
    section->SetBackground(0xff232323);
    section->SetCornerRadius(13);
    section->SetPhysicalBorder(1, 0xff303030);
    section->SetAttribute("padding-top", "1");
    section->SetAttribute("padding-bottom", "2");
    return section;
}

/**
 * @brief Add a settings row with an icon and two lines of text.
 * @param section Category host.
 * @param icon Bundled asset stem.
 * @param color Icon backing.
 * @param title Caption key.
 * @param description Resolved subtitle.
 * @return Attached row.
 */
Panel Setting(
    Group&             section,
    const char*        icon,
    SkColor            color,
    const char*        title,
    const std::string& description) {
    if (!section.GetChildren().empty()) {
        InsetRule(section, 21);
    }
    auto row = Box(section, 15, true);
    Style(
        *row,
        {
            {            "height",             "63"},
            {"padding-horizontal",             "21"},
            {  "hover-background",        "#282828"},
            {     "corner-radius",             "10"},
            {        "transition", "115ms ease-out"}
    });
    auto mark = Box(*row);
    Style(
        *mark,
        {
            {          "width",     "34"},
            {         "height",     "34"},
            {  "corner-radius",     "10"},
            {    "align-items", "center"},
            {"justify-content", "center"}
    });
    mark->SetBackground(color);
    Art(*mark, std::string("icons/") + icon + ".svg", 18);
    auto labels = Box(*row, 3);
    Grow(*labels);
    Line(*labels, Text(title), 13)->SetAttribute("font-weight", "400");
    auto note = Paragraph(*labels, description);
    note->SetFontSize(12);
    return row;
}

/**
 * @brief Attach a switch initialized from a system or application setting.
 * @param desktop Session owner.
 * @param row Setting host.
 * @param title Localized caption key.
 * @param checked Initial checked state.
 * @return Attached switch without a change listener.
 */
std::shared_ptr<UI::Switch>
SettingSwitch(Desktop& desktop, Group& row, const char* title, bool checked) {
    auto control = std::make_shared<UI::Switch>("", SkSize::Make(41, 24));
    control->SetChecked(checked);
    Style(
        *control,
        {
            {                  "id",       title},
            { "accessibility-label", Text(title)},
            {     "off-track-color",   "#505664"},
            {        "button-color",   "#3484fa"},
            {"indicator-mark-color",   "#fafafa"},
            {              "height",        "36"},
            {               "width",        "51"},
            {        "margin-right",        "-5"}
    });
    control->SetToggleAnimationEnabled(desktop.Motion());
    row.AddChild(control);
    return control;
}

/**
 * @brief Attach a persistent switch to the current row.
 * @param desktop Session owner.
 * @param row Setting host.
 * @param title Localized caption key.
 * @param key Storage key.
 * @param initial Default for first use.
 * @return Attached switch.
 */
std::shared_ptr<UI::Switch>
Toggle(Desktop& desktop, Group& row, const char* title, const std::string& key, bool initial) {
    auto control = SettingSwitch(
        desktop, row, title, desktop.preferences_.Get(key, initial ? "on" : "off") == "on");
    control->SetOnCheckedChanged([&desktop, key](bool enabled) {
        if (!desktop.preferences_.Put(key, enabled ? "on" : "off")) {
            desktop.Refresh(Text("writeError"));
        } else if (key == "motion") {
            desktop.motion_ = enabled;
            desktop.Refresh();
        } else if (key.ends_with(".gc")) {
            desktop.Refresh(Text("appliedAfterOpen"));
        }
    });
    return control;
}

/**
 * @brief Create a dark dropdown with keyboard navigation.
 * @param desktop Session owner.
 * @param row Setting host.
 * @param id Stable control identifier.
 * @param items Option labels.
 * @param selected Active index.
 * @param change Index change handler.
 */
void Choices(
    Desktop&                       desktop,
    Group&                         row,
    const char*                    id,
    std::vector<std::string>       items,
    std::size_t                    selected,
    UI::ComboBox::SelectionHandler change) {
    auto choice = std::make_shared<UI::ComboBox>();
    Style(
        *choice,
        {
            {              "id",        id},
            {          "height",      "31"},
            {           "width",     "143"},
            {       "font-size",      "13"},
            {    "button-color", "#292929"},
            {      "text-color", "#eaeaea"},
            {   "corner-radius",       "7"},
            {"hover-background", "#353535"},
            {   "pressed-color", "#222222"}
    });
    choice->SetPhysicalBorder(1, 0xff414141);
    ChoiceStyle(*choice, desktop.Motion(), 156);
    choice->SetItems(std::move(items));
    choice->SetSelectedIndex(selected);
    choice->SetOnSelectionChanged(std::move(change));
    row.AddChild(choice);
}

}  // namespace XOS::PocketFolder
