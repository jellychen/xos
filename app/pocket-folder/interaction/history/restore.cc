/**
 * @file restore.cc
 * @brief Identify the restore target, current edits and backup policy before switching.
 */

#include "inspector.h"
#include "../main/pages.h"
#include "../dialog/fields.h"
#include "../dialog/modal.h"
#include "../../biz/history/restore.h"

namespace XOS::PocketFolder::Detail {

namespace {

/**
 * @brief Revalidate the selected target after the final external writer has disconnected.
 * @param desktop Owner of the working tree.
 * @param workspace Name confirmed by the user.
 * @param scope Stable disk and workspace identity.
 * @param plan Confirmed target, change state and backup choice.
 * @return Empty on success, otherwise a localized explanation.
 */
std::string ApplyRestore(
    Desktop&           desktop,
    const std::string& workspace,
    const std::string& scope,
    const RestorePlan& plan) {
    auto* disk = desktop.disk_;
    if (!disk || !disk->SameFile() || desktop.selected_ != workspace ||
        disk->Scope(workspace) != scope || desktop.revision_ != plan.version_ ||
        desktop.page_ != Page::HISTORY ||
        (desktop.preferences_.Get(scope + "backup", "on") == "on") != plan.backup_) {
        return Text("restoreChanged");
    }
    if (disk->Busy()) {
        return Text("restoreNotReady");
    }
    const auto result = disk->Use(workspace, [&](Workspace& space) {
        return RestoreVersion(space, plan, Text("beforeRestore"));
    });
    if (result != Status::SUCCESS) {
        return result == Status::CONFLICT ? Text("restoreChanged") : Explain(result);
    }
    desktop.Refresh(Text("restored") + " · v" + std::to_string(plan.version_));
    return {};
}

}  // namespace

/**
 * @brief Display a guarded confirmation or explain the action blocking recovery.
 * @param desktop Active session.
 * @param version Target snapshot identifier.
 * @param name Display label for the selected version.
 */
void ConfirmRestore(Desktop& desktop, std::int64_t version, const std::string& name) {
    const auto workspace = desktop.selected_;
    const auto scope     = desktop.disk_->Scope(workspace);
    if (scope.empty()) {
        desktop.Refresh(Text("error"));
        return;
    }
    const bool mounted = desktop.disk_->MountCount() != 0;
    if (desktop.after_disconnect_ || (!mounted && desktop.disk_->Busy())) {
        desktop.Refresh(Text("restoreNotReady"));
        return;
    }
    RestorePlan plan;
    plan.version_ = version;
    plan.backup_  = desktop.preferences_.Get(scope + "backup", "on") == "on";
    // With protection disabled, wait for a stable view before asking to discard edits.
    const bool disconnectFirst = mounted && !plan.backup_;
    if (!disconnectFirst) {
        const auto status = desktop.disk_->Use(
            workspace, [&](Workspace& space) { return InspectRestore(space, plan); });
        if (status != Status::SUCCESS) {
            desktop.Refresh(Explain(status));
            return;
        }
    }

    const auto title = Text(
        disconnectFirst ? "restoreMounted"
        : plan.full_    ? "restoreCap"
                        : "restoreQuestion");
    auto form = Form(title);
    WorkspacePreview(desktop, *form, workspace);
    if (disconnectFirst || plan.full_) {
        Paragraph(*form, Text(disconnectFirst ? "unmountFirst" : "restoreBlocked"));
        (void)Present(
            desktop,
            form,
            title,
            Text(disconnectFirst ? "disconnectContinue" : "limitManage"),
            [&desktop, disconnectFirst, scope, version, name, workspace] {
                if (!disconnectFirst) {
                    desktop.settings_tab_ = SettingsTab::WORKSPACE;
                    desktop.Go(Page::SETTINGS);
                    return std::string{};
                }
                if (!desktop.disk_ || desktop.disk_->Scope(workspace) != scope ||
                    desktop.selected_ != workspace) {
                    return Text("restoreChanged");
                }
                if (auto* connection = desktop.disk_->Connection()) {
                    const auto status = connection->Stop();
                    if (status != Status::SUCCESS) {
                        return Explain(status);
                    }
                }
                // Reinspect the working files after the last external writer is gone.
                desktop.after_disconnect_ = [&desktop, workspace, scope, version, name] {
                    if (desktop.selected_ == workspace &&
                        desktop.disk_->Scope(workspace) == scope && desktop.revision_ == version) {
                        ConfirmRestore(desktop, version, name);
                    }
                };
                return std::string{};
            });
        return;
    }

    const auto caption = "v" + std::to_string(version) + " · " + name;
    auto       target =
        Paragraph(*form, Text("restoreTarget") + " " + caption + "\n" + Text("restoreScope"));
    target->SetAttribute("id", "restore-target");
    target->SetAttribute("min-height", "44");
    target->SetTextColor(0xffbcbcbc);
    if (mounted) {
        Paragraph(*form, Text("restoreReconnect"));
    }
    if (plan.changed_) {
        auto tip = Box(*form, 10, true);
        Style(
            *tip,
            {
                {                "id", plan.backup_ ? "restore-protected" : "restore-loss"},
                {        "min-height",                                                "47"},
                {"padding-horizontal",                                                "14"},
                {  "padding-vertical",                                                "10"},
                {     "corner-radius",                                                 "9"}
        });
        tip->SetBackground(plan.backup_ ? 0xff292f36 : 0xff362b2c);
        tip->SetPhysicalBorder(1, plan.backup_ ? 0xff364963 : 0xff604043);
        Art(*tip, plan.backup_ ? "icons/Info.svg" : "icons/Warning.svg", 15);
        auto note = Paragraph(*tip, Text(plan.backup_ ? "restoreProtect" : "restoreWarning"));
        note->SetTextColor(plan.backup_ ? 0xffa5c9ff : kRisk);
        Grow(*note);
    }
    (void)Present(
        desktop,
        form,
        title,
        Text("restoreConfirm"),
        [&desktop, workspace, scope, plan, mounted] {
            if (!mounted) {
                return ApplyRestore(desktop, workspace, scope, plan);
            }
            if (!desktop.disk_ || desktop.selected_ != workspace ||
                desktop.disk_->Scope(workspace) != scope || desktop.revision_ != plan.version_ ||
                !desktop.disk_->Connection() || desktop.after_disconnect_) {
                return Text("restoreChanged");
            }
            const auto status = desktop.disk_->Connection()->Stop();
            if (status != Status::SUCCESS) {
                return Explain(status);
            }
            desktop.after_disconnect_ = [&desktop, workspace, scope, plan] {
                const auto error = ApplyRestore(desktop, workspace, scope, plan);
                if (!error.empty()) {
                    desktop.Refresh(error);
                    return;
                }
                OpenFolder(desktop, {});
                if (desktop.disk_->Connection()) {
                    desktop.Refresh(Text("restored") + " · v" + std::to_string(plan.version_));
                }
            };
            return std::string{};
        },
        plan.changed_ && !plan.backup_);
}

}  // namespace XOS::PocketFolder::Detail
