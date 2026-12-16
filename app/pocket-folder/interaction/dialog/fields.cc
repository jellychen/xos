/**
 * @file fields.cc
 * @brief Builds consistent workspace previews and accessible form controls.
 */

#include "fields.h"
#include "../shared/workspace-art.h"
#include <common/strings/utf8.h>
#include <algorithm>

namespace XOS::PocketFolder {

/**
 * @brief Check the name independently of the directory selected in the host picker.
 * @param name One UTF-8 path component.
 * @return False for malformed, special or unsupported names.
 */
bool ValidComponent(std::string_view name) {
    if (name.empty() || name.size() > 255 || name == "." || name == ".." ||
        name.find_first_not_of(" ") == name.npos || name.find_first_of("/\\") != name.npos ||
        !Common::IsValidUtf8(name) ||
        std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; })) {
        return false;
    }
#ifdef _WIN32
    return name.find_first_of(":*?\"<>|") == name.npos && name.back() != '.' && name.back() != ' ';
#else
    return true;
#endif
}

/**
 * @brief Render the workspace associated with an operation using current volume data.
 * @param desktop Active desktop.
 * @param form Parent form layout.
 * @param name Workspace to describe.
 * @return Number of retained snapshots, or zero when unavailable.
 */
std::size_t WorkspacePreview(Desktop& desktop, Group& form, const std::string& name) {
    auto row = Box(form, 13, true);
    Style(
        *row,
        {
            {                "id", "workspace-preview"},
            {"padding-horizontal",                "14"},
            {            "height",                "70"},
            {     "corner-radius",                "11"}
    });
    row->SetBackground(0xff2d2d2d);
    row->SetPhysicalBorder(1, 0xff383838);

    // Use the same compact artwork as the list, regardless of its current sort.
    WorkspaceArt(*row, desktop.disk_->Color(name), 49)->SetSize(SkSize::Make(49, 43));
    auto words = Box(*row, 2);
    Grow(*words);
    Line(*words, name, 15);

    Status      status  = Status::SUCCESS;
    const auto* summary = desktop.disk_->Describe(name, status);
    const auto  note = summary
                           ? Size(summary->bytes_) + "  ·  " + std::to_string(summary->count_) +
                                 " " + Text(summary->count_ == 1 ? "versionUnit" : "versionUnits")
                           : Explain(status);
    Line(*words, note, 12, summary ? 0xffa8b2c4 : kRisk);
    return summary ? summary->count_ : 0;
}

/**
 * @brief Group a persistent field label with its input.
 * @param form Parent form.
 * @param key Localized label key.
 * @return Column for the input.
 */
Panel LabeledField(Group& form, const char* key) {
    auto column = Box(form, 7);
    Line(*column, Text(key));
    return column;
}

/**
 * @brief Append a small line of guidance following a control.
 * @param form Parent form.
 * @param key Localized description key.
 */
void FieldNote(Group& form, const char* key) {
    auto note = Paragraph(form, Text(key));
    note->SetFontSize(12);
    note->SetAttribute("margin-top", "-7");
}

/**
 * @brief Create a local checkbox whose value is applied only on submission.
 * @param form Parent layout.
 * @param key Caption key and control identifier.
 * @param checked Initial selection.
 * @return Checkbox owned by the form.
 */
std::shared_ptr<UI::CheckBox> Option(Group& form, const char* key, bool checked) {
    auto item = std::make_shared<UI::CheckBox>(Text(key));
    item->SetChecked(checked);
    item->SetTextColor(kInk);
    Style(
        *item,
        {
            {                    "id",              key},
            {                "height",             "24"},
            {            "min-height",             "24"},
            {           "font-weight",            "300"},
            {           "margin-left",             "-5"},
            {               "padding",              "0"},
            {             "font-size",             "13"},
            {            "text-align",           "left"},
            {          "button-color",        "#3484fa"},
            {       "indicator-color",        "#393939"},
            {"indicator-border-color",        "#797979"},
            {  "indicator-mark-color",        "#ffffff"},
            {      "focus-ring-color",        "#6da8ff"},
            {         "corner-radius",              "6"},
            {      "hover-background",        "#353535"},
            {            "transition", "100ms ease-out"}
    });
    form.AddChild(item);
    return item;
}

}  // namespace XOS::PocketFolder
