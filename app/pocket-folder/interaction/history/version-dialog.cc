/**
 * @file version-dialog.cc
 * @brief Collects a UTF-8 version description with the native Sublime editor.
 */

#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../dialog/fields.h"
#include "../../biz/history/version-log.h"
#include "../../biz/history/save-plan.h"
#include "../../biz/settings/files.h"
#include <algorithm>
#include <components/ui/view/controller/ext/sublime-editor.h>

namespace XOS::PocketFolder {

/**
 * @brief Collect one log for the exact set of eligible workspaces in this dialog.
 * @param desktop Active session.
 * @param all Capture every changed workspace on the disk, independent of the filter.
 */
void VersionDialog(Desktop& desktop, bool all) {
    auto* disk = desktop.disk_;
    if (!disk || !disk->Online() || !disk->SameFile()) {
        desktop.Refresh(Text("diskChanged"));
        return;
    }

    std::vector<SaveTarget> targets;
    Status                  status = Status::SUCCESS;
    if (all) {
        std::vector<std::string> names;
        status = disk->List(names);
        for (const auto& name : names) {
            if (status != Status::SUCCESS) {
                break;
            }
            status = PlanSave(*disk, name, true, targets);
        }
    } else {
        status = PlanSave(*disk, desktop.selected_, false, targets);
    }
    if (status != Status::SUCCESS || targets.empty()) {
        desktop.Refresh(status == Status::SUCCESS ? Text("unchanged") : Explain(status));
        return;
    }

    const auto title = Text(all ? "saveAllTitle" : "saveWorkspace");
    auto       form  = Form(title);
    if (all) {
        Subject(
            *form,
            "icons/LayersBlue.svg",
            DisplayPath(disk->Path().stem()),
            Text("saveAllCount") + " " + std::to_string(targets.size()));
    } else {
        WorkspacePreview(desktop, *form, desktop.selected_);
    }
    auto notes = Box(*form, 7);
    notes->SetAttribute("margin-top", "2");
    auto header = Box(*notes, 8, true);
    Line(*header, Text("saveNote"));
    auto count = Line(*header, "0 / 2048", 12, kQuiet);
    count->SetAttribute("id", "note-count");
    auto editor = std::make_shared<UI::SublimeEditor>();
    editor->SetLineNumbersVisible(false);
    InputStyle(*editor, Text("note"), 140);
    editor->SetAttribute("id", "version-note");
    notes->AddChild(editor);
    // Show the retention consequence before a successful publication can evict history.
    const auto prunes = std::count_if(
        targets.begin(), targets.end(), [](const SaveTarget& target) { return target.Prunes(); });
    if (prunes) {
        auto warning = Box(*form, 9, true);
        Style(
            *warning,
            {
                {                "id", "prune-warning"},
                {        "min-height",            "46"},
                {"padding-horizontal",            "12"},
                {  "padding-vertical",             "9"},
                {     "corner-radius",             "8"}
        });
        warning->SetBackground(0xff352d23);
        warning->SetPhysicalBorder(1, 0xff5e4931);
        Art(*warning, "icons/Warning.svg", 15);
        auto notice = Paragraph(
            *warning,
            all ? Text("saveAllPrunes") + " " + std::to_string(prunes) : Text("savePrunes"));
        notice->SetTextColor(0xffefbd72);
        Grow(*notice);
    } else {
        FieldNote(*form, all ? "saveAllScope" : "saveScope");
    }

    auto save = Present(
        desktop,
        form,
        title,
        Text(all ? "saveAll" : "save"),
        [&desktop, disk, editor, all, targets = std::move(targets)] {
            const auto note = editor->GetText();
            if (!ValidLog(note)) {
                return Text("logLimit");
            }
            if (desktop.disk_ != disk || (!all && desktop.selected_ != targets.front().name_)) {
                return Text("diskChanged");
            }

            std::size_t saved  = 0;
            std::size_t failed = 0;
            std::string error;
            for (const auto& target : targets) {
                const auto result = PublishSave(*disk, target, note);
                if (result == Status::SUCCESS) {
                    ++saved;
                } else if (result != Status::NO_CHANGES) {
                    if (error.empty()) {
                        error = target.name_ + " · " + Explain(result);
                    }
                    ++failed;
                }
            }
            if (!saved) {
                return failed ? error : Text("unchanged");
            }
            desktop.revision_ = 0;
            desktop.history_query_.clear();
            if (!all) {
                return Complete(desktop, Status::SUCCESS);
            }
            auto message = Text("saveAllDone") + " " + std::to_string(saved);
            if (failed) {
                message +=
                    " · " + Text("saveAllFailed") + " " + std::to_string(failed) + " · " + error;
            }
            desktop.Refresh(message);
            return std::string{};
        });

    /* An IME may compose beyond the limit. Leave its text intact and block publication. */
    editor->SetOnTextChanged([count, button = std::weak_ptr(save)](UI::TextField& field) {
        const auto length  = Common::CountUtf8(field.GetText()).value_or(kLogLimit + 1);
        const bool allowed = length <= kLogLimit;
        count->SetText(std::to_string(length) + " / 2048");
        count->SetTextColor(allowed ? kQuiet : kRisk);
        if (const auto action = button.lock()) {
            action->SetEnabled(allowed);
        }
    });
}

}  // namespace XOS::PocketFolder
