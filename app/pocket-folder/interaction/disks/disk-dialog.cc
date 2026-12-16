/**
 * @file disk-dialog.cc
 * @brief Creates or opens a storage disk using a nested destination picker.
 */

#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../dialog/fields.h"
#include "../../biz/settings/files.h"
#include "../shared/motion.h"

namespace XOS::PocketFolder {

namespace {

/**
 * @brief Present the disk artwork and explain the allocation model.
 * @param form Parent dialog.
 */
void Introduction(Group& form) {
    auto row = Box(form, 17, true);
    Style(
        *row,
        {
            {            "height", "102"},
            {"padding-horizontal",  "12"},
            {     "corner-radius",  "11"},
            {     "margin-bottom",   "6"}
    });
    row->SetBackgroundGradient(20, 0xff2e3b50, 0xff2a3343);
    row->SetPhysicalBorder(1, 0xff3d4a61);
    auto glyph = Box(*row);
    glyph->SetSize(SkSize::Make(94, 72));
    Art(*glyph, "images/disk.svg", 94)->SetSize(SkSize::Make(94, 72));
    auto badge = Box(*glyph);
    Style(
        *badge,
        {
            {"position", "absolute"},
            {    "left",       "30"},
            {     "top",       "11"}
    });
    Brand(*badge, 34);
    auto copy = Box(*row, 6);
    Grow(*copy);
    Line(*copy, Text("diskIntro"), 15);
    auto note = Paragraph(*copy, Text("diskGrow"));
    note->SetTextColor(0xffadbed8);
    note->SetFontSize(12);
}

/**
 * @brief Let the user select a host folder and inspect its available space.
 * @param desktop Active desktop.
 * @param form Parent dialog.
 * @return Selected folder, empty until selection.
 */
std::shared_ptr<std::filesystem::path> Destination(Desktop& desktop, Group& form) {
    auto path  = std::make_shared<std::filesystem::path>();
    auto field = LabeledField(form, "diskDestination");
    field->SetAttribute("margin-bottom", "2");
    auto line = Box(*field, 10, true);
    Style(
        *line,
        {
            {            "height", "40"},
            {"padding-horizontal", "11"},
            {     "corner-radius",  "8"}
    });
    line->SetBackground(0xff1e222a);
    line->SetPhysicalBorder(1, 0xff404550);
    Art(*line, "icons/FolderOpen.svg", 16);
    auto label = Line(*line, Text("diskFolder"), 13, 0xffbdc7d6);
    Grow(*label);
    Art(*line, "icons/ChevronDown.svg", 14);
    auto space = Line(*field, Text("createHint"), 12, kQuiet);
    space->SetAttribute("id", "free-space");
    auto choose = RowAction(*line, Text("choose"), [&desktop, path, label, space] {
        Pick(
            desktop,
            UI::FilePickerMode::OPEN_DIRECTORY,
            Text("diskDestination"),
            {},
            [path, label, space](const auto& selected) {
                *path = selected;
                label->SetText(DisplayPath(selected));
                std::error_code error;
                const auto      info = std::filesystem::space(selected, error);
                space->SetText(
                    error ? Text("invalid") : Text("diskFree") + "  " + Size(info.available));
            });
    });
    choose->SetAttribute("id", "disk-folder");
    line->SetAttribute("hover-background", "#2a3240");
    return path;
}

/**
 * @brief Create a new disk and its first workspace without replacing an existing file.
 * @param desktop Owner of the empty session.
 * @param directory User-selected host folder.
 * @param name Validated workspace name captured when the picker opened.
 */
void CreateFirstWorkspace(
    Desktop&                     desktop,
    const std::filesystem::path& directory,
    const std::string&           name) {
    if (desktop.disk_) {
        return;
    }
    std::error_code error;
    if (!directory.is_absolute() || !std::filesystem::is_directory(directory, error) || error) {
        desktop.Refresh(Text("diskNoFolder"));
        return;
    }
    const auto status = desktop.AddDisk(directory / HostPath(name + ".strata"), true);
    if (status != Status::SUCCESS) {
        desktop.Refresh(Explain(status));
        return;
    }
    const auto result = desktop.disk_->Catalog().CreateWorkspace(name);
    if (result != Status::SUCCESS) {
        desktop.Refresh(Text("diskPartial") + " · " + Explain(result));
        return;
    }
    desktop.selected_ = name;
    OpenFolder(desktop, name);
}

}  // namespace

/**
 * @brief Offer two direct entry points without preselecting a storage location.
 * @param desktop Empty desktop that will own the chosen disk.
 * @param root Client area below any platform window controls.
 */
void FirstFolder(Desktop& desktop, Group& root) {
    auto header = Box(root, 8, true);
    Style(
        *header,
        {
            {       "height", "48"},
            {"padding-right", "16"}
    });
    auto drag = Box(*header);
    Grow(*drag);
    drag->SetAttribute("height", "44");
    header->SetWindowDrag(true);
    Act(*header, Text("settings"), [&desktop] { desktop.Go(Page::SETTINGS); }, kCanvas, "Settings");

    auto center = Box(root, 8);
    Grow(*center);
    Style(
        *center,
        {
            {    "align-items", "center"},
            {"justify-content", "center"},
            { "padding-bottom",     "48"}
    });
    Brand(*center, 82);
    auto title = Line(*center, Text("app"), 23);
    title->SetAttribute("font-weight", "600");
    Line(*center, Text("quickIntro"), 13, kQuiet);

    auto actions = Box(*center, 10);
    Style(
        *actions,
        {
            {     "width", "338"},
            {"margin-top",  "14"}
    });
    Line(*actions, Text("name"), 13);
    auto field = Input(*actions, Text("nameHint"), desktop.first_name_);
    field->SetAttribute("id", "first-name");
    field->SetAttribute("accessibility-label", Text("name"));
    auto buttons = Box(*actions, 10);
    auto error   = Paragraph(
        *actions, desktop.message_.empty() ? Text("firstLocationHint") : desktop.message_);
    field->SetOnTextChanged([&desktop, error](UI::TextField& input) {
        desktop.first_name_ = input.GetText();
        desktop.message_.clear();
        error->SetText(Text("firstLocationHint"));
        error->SetTextColor(kQuiet);
    });
    auto choose = [&desktop, entry = std::weak_ptr(field), error] {
        auto input = entry.lock();
        if (!input || desktop.disk_ || input->HasMarkedText()) {
            return;
        }
        const auto name = input->GetText();
        if (!ValidComponent(name) || name.size() > 248) {
            error->SetText(Text(name.size() > 248 ? "diskTooLong" : "workspaceInvalid"));
            error->SetTextColor(kRisk);
            (void)input->RequestFocus();
            return;
        }
        Pick(
            desktop,
            UI::FilePickerMode::OPEN_DIRECTORY,
            Text("workspaceLocation") + "  " + name + ".strata",
            {},
            [&desktop, name](const auto& directory) {
                CreateFirstWorkspace(desktop, directory, name);
            });
    };
    field->AddEventListener("key-command", [choose](UI::ViewEvent& event) {
        if (std::get<UI::TextCommand>(event.GetValue()) == UI::TextCommand::ENTER) {
            event.PreventDefault();
            choose();
        }
    });
    auto create = Act(*buttons, Text("add"), choose, kAccent, "FolderPlus");
    Style(
        *create,
        {
            {    "id", "first-create"},
            {"height",           "36"}
    });
    auto open = Act(
        *buttons,
        Text("existingFolder"),
        [&desktop] { DiskDialog(desktop, false); },
        kControl,
        "FolderOpen");
    Style(
        *open,
        {
            {    "id", "first-open"},
            {"height",         "36"}
    });
    error->SetTextColor(desktop.message_.empty() ? kQuiet : kRisk);
    Style(
        *error,
        {
            {        "id", "first-hint"},
            { "font-size",         "12"},
            {     "width",       "100%"},
            {    "height",         "42"},
            {      "wrap",       "true"},
            {"text-align",     "center"}
    });
    if (!desktop.rendered_) {
        Reveal(*center, desktop.Motion());
    }
}

/**
 * @brief Show the new disk form or existing file picker.
 * @param desktop Current desktop.
 * @param create True to create.
 */
void DiskDialog(Desktop& desktop, bool create) {
    if (!create) {
        Pick(
            desktop,
            UI::FilePickerMode::OPEN_FILE,
            Text("openDisk"),
            {},
            [&desktop](const auto& path) {
                const auto result = desktop.AddDisk(path, false);
                if (result != Status::SUCCESS) {
                    desktop.Refresh(Explain(result));
                }
            },
            "strata");
        return;
    }
    auto form = Form(Text("newDisk"));
    Introduction(*form);
    auto disk = LabeledField(*form, "diskName");
    auto row  = Box(*disk, 0, true);
    auto name = Input(*row, Text("diskExample"));
    Grow(*name);
    Style(
        *name,
        {
            {           "id", "dialog-single-line"},
            {"padding-right",                 "66"}
    });
    auto suffix = Line(*row, ".strata", 13, kQuiet);
    suffix->SetAttribute("id", "disk-extension");
    name->SetOnTextChanged([suffix](UI::TextField& field) {
        suffix->SetVisible(!field.GetText().ends_with(".strata"));
    });
    Style(
        *suffix,
        {
            {"position", "absolute"},
            {   "right",       "11"}
    });
    auto directory = Destination(desktop, *form);
    Rule(*form);

    auto first = Option(*form, "diskFirst", true);
    auto area  = Box(*form, 14);
    Style(
        *area,
        {
            { "margin-left", "-5"},
            {"padding-left",  "5"}
    });
    auto field     = LabeledField(*area, "name");
    auto workspace = Input(*field, Text("nameHint"), Text("firstName"));
    workspace->SetAttribute("id", "disk-workspace");
    first->SetOnCheckedChanged([area, workspace](bool enabled) {
        workspace->SetEnabled(enabled);
        area->SetOpacity(enabled ? 1.f : .4f);
    });

    (void)Present(
        desktop,
        form,
        Text("newDisk"),
        Text("diskCreate"),
        [&desktop, name, directory, first, workspace] {
            // Keep absolute pasted destinations working when no separate directory was selected.
            auto       base   = *directory;
            auto       stem   = name->GetText();
            const auto pasted = HostPath(stem);
            if (base.empty() && pasted.is_absolute()) {
                base = pasted.parent_path();
                stem = DisplayPath(pasted.filename());
            }
            if (stem.ends_with(".strata")) {
                stem.resize(stem.size() - 7);
            }
            if (stem.size() > 248) {
                return Text("diskTooLong");
            }
            if (!ValidComponent(stem)) {
                return Text("invalid");
            }
            std::error_code error;
            if (!base.is_absolute() || !std::filesystem::is_directory(base, error) || error) {
                return Text("diskNoFolder");
            }
            const auto child = workspace->GetText();
            if (first->IsChecked() && !ValidComponent(child)) {
                return Text("workspaceInvalid");
            }

            const auto status = desktop.AddDisk(base / HostPath(stem + ".strata"), true);
            if (status != Status::SUCCESS || !first->IsChecked()) {
                return Complete(desktop, status);
            }
            // The new disk is committed. Keep it available if the next operation fails.
            const auto result = desktop.disk_->Catalog().CreateWorkspace(child);
            if (result != Status::SUCCESS) {
                desktop.Refresh(Text("diskPartial") + " · " + Explain(result));
                return std::string{};
            }
            desktop.selected_ = child;
            return Complete(desktop, Status::SUCCESS);
        },
        false,
        kDiskFormWidth);
}

}  // namespace XOS::PocketFolder
