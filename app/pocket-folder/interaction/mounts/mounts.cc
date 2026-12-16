/**
 * @file mounts.cc
 * @brief Binds native folder and drive mounts to the selected storage disk.
 */

#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../dialog/fields.h"
#include "../../biz/settings/files.h"

namespace XOS::PocketFolder {

/**
 * @brief Disconnect the entire volume without removing its contents.
 * @param desktop Current desktop.
 */
void DisconnectDisk(Desktop& desktop) {
    const auto label = DisplayPath(desktop.disk_->Path().stem());
    if (auto* attached = desktop.disk_->Connection()) {
        if (desktop.preferences_.Get("confirmUnmount") == "off") {
            const auto status = attached->Stop();
            desktop.Refresh(status == Status::SUCCESS ? std::string{} : Explain(status));
            return;
        }
        Confirm(
            desktop,
            Text("unmount"),
            label,
            attached->Target(),
            [&desktop, disk = desktop.disk_, target = attached->Target()] {
                if (desktop.disk_ != disk) {
                    return Text("diskChanged");
                }
                auto* current = disk->Connection();
                if (current && current->Target() != target) {
                    return Explain(Status::BUSY);
                }
                const auto result = current ? current->Stop() : Status::SUCCESS;
                if (result != Status::SUCCESS) {
                    return Explain(result);
                }
                desktop.Refresh();
                return std::string{};
            },
            false);
    }
}

/**
 * @brief Explain the desktop folder.
 * @param desktop Current desktop.
 */
void MountHelp(Desktop& desktop) {
    auto form = Form(Text("mountHelp"));
    Subject(*form, "icons/HardDrive.svg", Text("mountIntro"), Text("mountGuide"));
#ifdef __APPLE__
    Paragraph(*form, Text("finderImportHelp"));
#else
    Paragraph(*form, Text("mountHelpText"));
#endif
    (void)Present(desktop, form, Text("mountHelp"), Text("done"), [] { return std::string{}; });
}

/**
 * @brief Show just the selected disk and its one desktop action.
 * @param desktop Current session.
 * @param body Interior pane.
 */
void Mounts(Desktop& desktop, Group& body) {
    auto heading = Heading(body, Text("mounts"));
    auto help =
        Act(*heading, Text("mountHelp"), [&desktop] { MountHelp(desktop); }, kCanvas, "CircleHelp");
    help->SetAttribute("id", "mount-help");
    auto panel = Box(body, 10);
    Grow(*panel);
    Style(
        *panel,
        {
            {             "id", "mount-root"},
            {    "align-items",     "center"},
            {"justify-content",     "center"},
            { "padding-bottom",         "55"}
    });
    const auto* disk    = desktop.disk_;
    const bool  ready   = disk->MountCount() != 0;
    const bool  pending = disk->Connection() && !ready;
    Art(*panel, "images/detail.svg", 92);
    Line(*panel, DisplayPath(disk->Path().stem()), 18);
    Line(*panel, Text(ready ? "desktopReady" : "mountIntro"), 13, ready ? kGreen : kQuiet);
    auto row = Box(*panel, 8, true);
    row->SetAttribute("margin-top", "8");
    auto show = Act(
        *row,
        pending ? Text("changing")
        : ready ? FolderCommand()
                : Text("mount"),
        [&desktop] { OpenFolder(desktop, {}); },
        kAccent,
        "FolderOpen");
    show->SetAttribute("id", "mount-disk");
    show->SetEnabled(!pending);
    if (ready) {
        Act(
            *row, Text("unmount"), [&desktop] { DisconnectDisk(desktop); }, kControl, "Power")
            ->SetAttribute("id", "disconnect-disk");
    }
}

}  // namespace XOS::PocketFolder
