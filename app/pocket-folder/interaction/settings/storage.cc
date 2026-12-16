/**
 * @file storage.cc
 * @brief Configures shared cache budgets, maintenance and explicit disk closure.
 */

#include "controls.h"
#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../../biz/settings/files.h"
#include "../../biz/storage/cache-policy.h"
#include <algorithm>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Remove an online or offline disk from the session without deleting its file.
 * @param desktop Session owner.
 * @param row Storage details row.
 */
void CloseAction(Desktop& desktop, Group& row) {
    const bool checking =
        desktop.disk_->inspection_.Active() || desktop.disk_->Progress() == Maintenance::RUNNING;
    auto button = Act(
        row,
        Text("closeDisk"),
        [&desktop] {
            Confirm(
                desktop,
                Text("closeDisk"),
                DisplayPath(desktop.disk_->Path()),
                Text("diskHint"),
                [&desktop, closing = desktop.disk_] {
                    if (closing != desktop.disk_) {
                        return Explain(Status::BUSY);
                    }
                    const auto result = closing->Close();
                    if (result != Status::SUCCESS) {
                        return Explain(result);
                    }
                    desktop.Select(nullptr);
                    std::erase_if(desktop.disks_, [closing](const auto& disk) {
                        return disk.get() == closing;
                    });
                    if (!desktop.disks_.empty()) {
                        desktop.Select(desktop.disks_.front().get());
                    }
                    return std::string{};
                },
                false);
        },
        kControl,
        "Power");
    button->SetEnabled(!checking);
    button->SetOpacity(checking ? .47f : 1.f);
    button->SetAttribute("id", "close-disk");
}
}

/**
 * @brief Build cache and maintenance controls.
 * @param desktop Session owner.
 * @param list Scrollable settings.
 */
void StorageSettings(Desktop& desktop, Group& list) {
    if (!desktop.disk_) {
        Line(list, Text("notAvailable"), 14, kQuiet)->SetAttribute("margin-top", "24");
        return;
    }
    if (!desktop.disk_->Online()) {
        auto section = Category(list, "doctorGC");
        auto disk    = Setting(*section, "HardDrive", 0xff506b91, "settingDisk", Text("offline"));
        CloseAction(desktop, *disk);
        return;
    }
    auto       cache = Category(list, "cacheSection");
    const auto scope = desktop.disk_->Scope();
    if (scope.empty()) {
        Paragraph(*cache, Text("error"));
        return;
    }
    /*
     * Read and write the mode, not the computed size. This lets a disk retain
     * automatic sizing even if its current limit matches a manual preset.
     */
    const auto [content, metadata] = CachePolicies(Platform::PhysicalMemory());
    auto choose                    = [&](Group& row, const CachePolicy& policy) {
        const auto               key   = scope + policy.key_;
        const auto               index = policy.Index(desktop.preferences_.Get(key));
        std::vector<std::string> items;
        for (const auto value : policy.choices_) {
            if (value == "auto") {
                items.push_back(
                    Text("cacheAuto") + " · " + std::to_string(policy.automatic_) + " MiB");
            } else {
                items.push_back(value == "0" ? Text("offChoice") : std::string(value) + " MiB");
            }
        }
        Choices(
            desktop,
            row,
            policy.key_,
            std::move(items),
            index,
            [&desktop, values = policy.choices_, key](auto selected) {
                if (selected && *selected < values.size()) {
                    const bool saved = desktop.preferences_.Put(key, values[*selected]);
                    desktop.Refresh(Text(saved ? "appliedAfterOpen" : "writeError"));
                }
            });
    };
    auto files = Setting(*cache, "Database", 0xff357fdf, "fileCache", Text("cacheHint"));
    choose(*files, content);
    auto pages = Setting(*cache, "LayoutList", 0xff7363d0, "pageCache", Text("pageHint"));
    choose(*pages, metadata);
    auto tasks     = Category(list, "doctorGC");
    auto automatic = Setting(*tasks, "RefreshCw", 0xff178680, "autoClean", Text("autoCleanNote"));
    Toggle(desktop, *automatic, "autoClean", scope + "gc", true);
    const auto state       = desktop.disk_->Progress();
    const bool running     = state == Maintenance::RUNNING;
    const auto description = state == Maintenance::FAILED
                                 ? Explain(desktop.disk_->MaintenanceResult())
                                 : Text(
                                       running                          ? "maintenanceBusy"
                                       : state == Maintenance::MORE     ? "maintenanceMore"
                                       : state == Maintenance::FINISHED ? "maintenanceDone"
                                                                        : "manualNote");
    auto       disk        = Setting(*tasks, "HardDrive", 0xff506b91, "settingDisk", description);
    auto       run         = Act(
        *disk,
        Text(running ? "maintenanceActive" : "maintenance"),
        [&desktop] {
            const auto status = desktop.disk_->StartMaintenance();
            desktop.Refresh(status == Status::SUCCESS ? Text("scheduled") : Explain(status));
        },
        kControl,
        "RefreshCw");
    run->SetAttribute("id", "maintenance");
    run->SetEnabled(!running);
    run->SetOpacity(running ? .47f : 1.f);
    CloseAction(desktop, *disk);

    auto note = Box(list, 8, true);
    note->SetAttribute("height", "45");
    Art(*note, "icons/Info.svg", 14);
    Grow(*Line(*note, Text("cacheApply"), 12, kQuiet));
}

}  // namespace XOS::PocketFolder
