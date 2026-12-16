/**
 * @file actions.cc
 * @brief Keeps live edits, native file selection and background transfers together.
 */

#include "actions.h"
#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../../biz/storage/entries.h"
#include "../../biz/settings/files.h"
#include <limits>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Join a validated leaf to a workspace folder.
 * @param folder Absolute parent.
 * @param leaf Single component.
 * @return Workspace path.
 */
std::string Join(const std::string& folder, const std::string& leaf) {
    return folder == "/" ? "/" + leaf : folder + "/" + leaf;
}

/**
 * @brief Reject traversal and multi-component names.
 * @param name Proposed leaf.
 * @return True for a single named entry.
 */
bool ValidName(const std::string& name) {
    return name != "." && name != ".." && name.find_first_not_of(" \t\n\r") != name.npos &&
           name.find_first_of("/\\\n\r") == name.npos && name.find('\0') == name.npos;
}

/**
 * @brief Re-enumerate after a successful edit.
 * @param desktop Current desktop.
 * @param status Storage result.
 * @return Inline error message.
 */
std::string Reload(Desktop& desktop, Status status) {
    if (status != Status::SUCCESS) {
        return Explain(status);
    }
    desktop.file_query_.clear();
    Browse(desktop, 0, desktop.folder_);
    return {};
}

/**
 * @brief Create a folder or text file, or rename the selected entry.
 * @param desktop Current desktop.
 * @param folder True for a directory.
 * @param previous Existing leaf or empty when creating.
 */
void EditEntry(Desktop& desktop, bool folder, const std::string& previous) {
    if (desktop.version_) {
        return;
    }
    const bool create = previous.empty();
    const auto title  = Text(create ? (folder ? "addFolder" : "newFile") : "rename");
    auto       form   = Form(title);
    Subject(
        *form,
        folder ? "images/folder.svg" : "icons/FileText.svg",
        desktop.selected_ + "   " + desktop.folder_);
    auto field = Input(*form, Text(folder ? "folderName" : "filename"), previous);
    field->SetAttribute("id", "dialog-single-line");
    if (!create) {
        field->SetSelection(0, std::numeric_limits<std::size_t>::max());
    }
    Field editor;
    if (create && !folder) {
        Line(*form, Text("contents"));
        editor = Input(*form, "");
        editor->SetAttribute("id", "file-contents");
        (void)editor->SetMultiline(true);
        InputStyle(*editor, "", 154);
    }
    (void)Present(
        desktop,
        form,
        title,
        Text(create ? "create" : "rename"),
        [&desktop, previous, field, editor, folder] {
            const auto name = field->GetText();
            if (!ValidName(name)) {
                return Text("badEntry");
            }
            const auto path   = Join(desktop.folder_, name);
            const auto status = desktop.disk_->Use(desktop.selected_, [&](Workspace& workspace) {
                if (!previous.empty()) {
                    return RenameEntry(workspace, Join(desktop.folder_, previous), path);
                }
                return folder ? workspace.CreateDirectory(path)
                              : CreateText(workspace, path, editor->GetText());
            });
            return Reload(desktop, status);
        });
}

/**
 * @brief Start a background copy without keeping raw controls in the worker.
 * @param desktop Current desktop.
 * @param job Copy operation.
 */
void Transfer(Desktop& desktop, std::function<Status(Workspace&)> job) {
    auto&      directory = desktop.disk_->directory_;
    const bool history   = desktop.page_ == Page::HISTORY;
    const auto status =
        directory.Transfer(history ? "" : desktop.folder_, desktop.version_, std::move(job));
    if (history && status == Status::SUCCESS) {
        return;
    }
    desktop.Refresh(status == Status::SUCCESS ? std::string{} : Explain(status));
}

/**
 * @brief Avoid re-entering a mounted storage service during a volume transaction.
 * @param disk Target disk.
 * @param path Existing host file or export directory.
 * @return True for a location under one of the disk's mount roots.
 */
bool InsideMount(const Disk& disk, const std::filesystem::path& path) {
    const auto targets = disk.Targets();
    if (targets.empty()) {
        return false;
    }
    std::error_code error;
    auto            parent = std::filesystem::canonical(path, error);
    if (error) {
        return true;
    }
    while (!parent.empty()) {
        for (const auto& target : targets) {
            if (std::filesystem::equivalent(parent, HostPath(target), error)) {
                return true;
            }
        }
        if (parent == parent.root_path()) {
            break;
        }
        parent = parent.parent_path();
    }
    return false;
}

/**
 * @brief Import exactly one selected file with its original name.
 * @param desktop Current desktop.
 */
void Import(Desktop& desktop) {
    Pick(
        desktop, UI::FilePickerMode::OPEN_FILE, Text("import"), {}, [&desktop](const auto& source) {
            const auto name = DisplayPath(source.filename());
            if (!ValidName(name)) {
                desktop.Refresh(Text("badEntry"));
                return;
            }
            std::error_code error;
            if (std::filesystem::equivalent(source, desktop.disk_->Path(), error)) {
                desktop.Refresh(Text("invalid"));
                return;
            }
            if (InsideMount(*desktop.disk_, source)) {
                desktop.Refresh(Text("mountedCopy"));
                return;
            }
            const auto destination = Join(desktop.folder_, name);
            desktop.file_query_.clear();
            Transfer(desktop, [source, destination](Workspace& space) {
                return ImportFile(space, source, destination);
            });
        });
}
}

/**
 * @brief Append the create, import and folder commands to a live browser.
 * @param desktop Current desktop.
 * @param bar Directory toolbar.
 */
void AddFileActions(Desktop& desktop, Group& bar) {
    auto add = [&](const char* id, const char* icon, auto action) {
        auto button = Act(bar, Text(id), action, kPaper, icon);
        Style(
            *button,
            {
                {                "id",   id},
                {         "font-size", "12"},
                {            "height", "27"},
                {         "icon-size", "14"},
                {"padding-horizontal",  "6"},
                {          "icon-gap",  "4"}
        });
    };
    add("newFile", "FileText", [&desktop] { EditEntry(desktop, false, {}); });
    add("addFolder", "FolderPlus", [&desktop] { EditEntry(desktop, true, {}); });
    add("import", "HardDriveDownload", [&desktop] { Import(desktop); });
}

/**
 * @brief Bind rename and deletion to the selected live entry.
 * @param desktop Current desktop.
 * @param panel Inspector.
 * @param name Leaf name.
 * @param folder True for a directory.
 */
void EntryActions(Desktop& desktop, Group& panel, const std::string& name, bool folder) {
    auto row    = Box(panel, 8, true);
    auto rename = Act(
        *row,
        Text("rename"),
        [&desktop, name, folder] { EditEntry(desktop, folder, name); },
        kControl,
        "Pencil");
    auto remove = Act(
        *row,
        Text("remove"),
        [&desktop, name, folder] {
            Confirm(
                desktop,
                Text("remove"),
                name,
                Text(folder ? "removeDirectory" : "removeEntry"),
                [&desktop, name, folder] {
                    const auto path = Join(desktop.folder_, name);
                    const auto status =
                        desktop.disk_->Use(desktop.selected_, [&](Workspace& workspace) {
                            if (!folder) {
                                return workspace.RemoveFile(path);
                            }
                            return workspace.RemoveDirectory(path);
                        });
                    if (folder && status != Status::SUCCESS && errno == ENOTEMPTY) {
                        return Text("nonempty");
                    }
                    return Reload(desktop, status);
                });
        },
        0xff292020,
        "Trash2");
    remove->SetTextColor(kRisk);
    rename->SetAttribute("id", "entry-rename");
    remove->SetAttribute("id", "entry-delete");
    Grow(*rename);
    Grow(*remove);
}

/**
 * @brief Export a live or historical file to a fresh path.
 * @param desktop Current desktop.
 * @param path Absolute workspace path.
 * @param version Historical identifier or zero for live content.
 */
void ExportEntry(Desktop& desktop, const std::string& path, std::int64_t version) {
    Pick(
        desktop,
        UI::FilePickerMode::SAVE_FILE,
        Text("export"),
        HostPath(path).filename(),
        [&desktop, version, path](const auto& destination) {
            if (InsideMount(*desktop.disk_, destination.parent_path())) {
                desktop.Refresh(Text("mountedCopy"));
                return;
            }
            Transfer(desktop, [version, path, destination](Workspace& workspace) {
                return version ? workspace.At(version).ExportFile(path, destination)
                               : ExportLive(workspace, path, destination);
            });
        });
}

}  // namespace XOS::PocketFolder
