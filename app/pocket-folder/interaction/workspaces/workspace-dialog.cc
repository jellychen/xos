/**
 * @file workspace-dialog.cc
 * @brief Bind folder colors, names and irreversible actions to the active storage disk.
 */

#include "workspace-dialog.h"
#include "../shared/workspace-art.h"
#include "../dialog/fields.h"
#include "../dialog/modal.h"
#include "../../biz/settings/files.h"
#include <algorithm>
#include <array>
#include <limits>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Update a single branch preview as the candidate color changes.
 * @param form Create or rename form.
 * @param initial Existing folder color or the default blue.
 * @param preview Fixed branch symbol beside the workspace name.
 * @return Draft color committed only after confirmation.
 */
std::shared_ptr<std::size_t>
ColorPicker(Group& form, std::size_t initial, const std::shared_ptr<UI::SvgView>& preview) {
    auto choice = std::make_shared<std::size_t>(initial);
    auto field  = LabeledField(form, "workspaceColor");
    auto row    = Box(*field, 0, true);
    row->SetAttribute("justify-content", "space-between");
    std::array<std::weak_ptr<Group>, Disk::color_count_> rings;
    for (std::size_t i = 0; i < rings.size(); ++i) {
        auto slot = Box(*row);
        Style(
            *slot,
            {
                {          "width",     "47"},
                {         "height",     "32"},
                {    "align-items", "center"},
                {"justify-content", "center"},
                {  "corner-radius",      "7"}
        });
        auto ring = Box(*slot);
        Style(
            *ring,
            {
                {          "width",     "26"},
                {         "height",     "26"},
                {    "align-items", "center"},
                {"justify-content", "center"},
                {  "corner-radius",     "13"}
        });
        ring->SetBorder(1.5f, *choice == i ? kInk : SK_ColorTRANSPARENT);
        auto swatch = Box(*ring);
        swatch->SetSize(SkSize::Make(18, 18));
        swatch->SetCornerRadius(9);
        swatch->SetBackground(FolderColor(i));
        rings[i] = ring;
    }
    for (std::size_t i = 0; i < rings.size(); ++i) {
        const auto key  = "workspaceColor" + std::to_string(i);
        auto       slot = row->GetChildren()[i];
        auto button = RowAction(static_cast<Group&>(*slot), Text(key), [choice, rings, preview, i] {
            if (*choice == i) {
                return;
            }
            if (auto previous = rings[*choice].lock()) {
                previous->SetBorder(1.5f, SK_ColorTRANSPARENT);
            }
            *choice = i;
            if (auto selected = rings[i].lock()) {
                selected->SetBorder(1.5f, kInk);
            }
            SetWorkspaceArt(*preview, i);
        });
        button->SetAttribute("id", key);
        slot->SetAttribute("hover-background", "#383838");
    }
    return choice;
}
}

/**
 * @brief Present a create or rename form for the selected storage disk.
 * @param desktop Current desktop.
 * @param rename True for an existing workspace.
 */
void EditWorkspace(Desktop& desktop, bool rename) {
    const auto name  = rename ? desktop.selected_ : std::string{};
    const auto title = Text(rename ? "renameSpace" : "add");
    auto       form  = Form(title);
    if (desktop.disks_.size() > 1) {
        auto disk = Box(*form, 10, true);
        Style(
            *disk,
            {
                {            "height", "41"},
                {"padding-horizontal", "12"},
                {     "corner-radius",  "8"}
        });
        disk->SetBackground(0xff2d2d2d);
        disk->SetPhysicalBorder(1, 0xff414141);
        Art(*disk, "icons/HardDrive.svg", 16);
        Grow(*Line(*disk, DisplayPath(desktop.disk_->Path().filename()), 13, 0xffbebebe));
    }
    auto       field   = LabeledField(*form, "name");
    auto       entry   = Box(*field, 12, true);
    const auto initial = rename ? desktop.disk_->Color(name) : 0;
    auto       preview = WorkspaceArt(*entry, initial, 44);
    preview->SetSize(SkSize::Make(44, 38));
    preview->SetAttribute("id", "workspace-color-preview");
    auto input = Input(*entry, Text("nameHint"), name);
    Grow(*input);
    input->SetAttribute("id", "dialog-single-line");
    auto                          color = ColorPicker(*form, initial, preview);
    std::shared_ptr<UI::CheckBox> mount;
    if (rename) {
        input->SetSelection(0, std::numeric_limits<std::size_t>::max());
    } else {
        mount = Option(*form, "quickNote", true);
        mount->SetAttribute("margin-top", "-2");
    }
    if (rename) {
        auto note = Box(*form, 10, true);
        Style(
            *note,
            {
                {        "min-height", "47"},
                {"padding-horizontal", "15"},
                {  "padding-vertical", "10"},
                {     "corner-radius",  "9"}
        });
        note->SetBackground(0xff292f35);
        note->SetPhysicalBorder(1, 0xff38485d);
        Art(*note, "icons/Info.svg", 16);
        auto text = Paragraph(*note, Text("renameScope"));
        text->SetTextColor(0xffa5caff);
        Grow(*text);
    } else {
        FieldNote(*form, "newScope");
    }
    (void)Present(
        desktop,
        form,
        title,
        Text(rename ? "saveChanges" : "add"),
        [&desktop, name, input, color, mount] {
            const auto next = input->GetText();
            if (!ValidComponent(next)) {
                return Text("invalid");
            }
            auto&      catalog = desktop.disk_->Catalog();
            const auto result  = name.empty()   ? catalog.CreateWorkspace(next)
                                 : name == next ? Status::SUCCESS
                                                : catalog.RenameWorkspace(name, next);
            if (result != Status::SUCCESS) {
                return Explain(result);
            }

            // Catalog changes are already committed. Never offer to repeat creation on a profile
            // error.
            desktop.selected_ = next;
            const auto scope  = desktop.disk_->Scope(next);
            const bool saved =
                !scope.empty() && desktop.preferences_.Put(scope + "color", std::to_string(*color));
            if (mount && mount->IsChecked() && !scope.empty()) {
                desktop.open_after_create_ = scope;
            }
            desktop.Refresh(Text(saved ? "done" : "colorFailed"));
            return std::string{};
        });
}

/**
 * @brief Require the exact workspace name before deleting every version.
 * @param desktop Current desktop.
 */
void DeleteWorkspace(Desktop& desktop) {
    const auto name = desktop.selected_;
    auto       form = Form(Text("deleteSpace"));
    WorkspacePreview(desktop, *form, name);
    auto warning = Box(*form, 10, true);
    Style(
        *warning,
        {
            {        "min-height", "69"},
            {"padding-horizontal", "15"},
            {  "padding-vertical", "12"},
            {     "corner-radius",  "9"}
    });
    warning->SetBackground(0xff342b2c);
    warning->SetPhysicalBorder(1, 0xff613d40);
    Art(*warning, "icons/Danger.svg", 16);
    auto text = Paragraph(*warning, Text("deleteScope"));
    text->SetTextColor(kRisk);
    Grow(*text);
    auto field  = LabeledField(*form, "confirmWorkspace");
    auto input  = Input(*field, Text("name"));
    auto accept = Present(
        desktop,
        form,
        Text("deleteSpace"),
        Text("permanent"),
        [&desktop, input, name] {
            if (input->GetText() != name) {
                return Text("invalid");
            }
            return Complete(desktop, desktop.disk_->Catalog().DeleteWorkspace(name));
        },
        true);
    accept->SetEnabled(false);
    input->SetOnTextChanged([name, weak = std::weak_ptr(accept)](UI::TextField& field) {
        if (auto action = weak.lock()) {
            action->SetEnabled(field.GetText() == name);
        }
    });
}

}  // namespace XOS::PocketFolder
