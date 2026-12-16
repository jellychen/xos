/**
 * @file doctor.cc
 * @brief Presents live metrics and recovery options for an offline disk.
 */

#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../../biz/settings/files.h"

namespace XOS::PocketFolder {

namespace {
using Strata::Dev::DoctorMode;
using Strata::Dev::DoctorReport;

/**
 * @brief Run an inspection only after explicit confirmation on the same disk.
 * @param desktop Active desktop.
 * @param repair True for metadata recovery.
 */
void Start(Desktop& desktop, bool repair) {
    auto*      disk = desktop.disk_;
    const auto target =
        !repair && disk->MountCount() ? disk->Connection()->Target() : std::string{};
    auto submit = [&desktop, disk, repair, target] {
        if (desktop.disk_ != disk || desktop.Checking()) {
            return Explain(Status::BUSY);
        }
        const auto result =
            target.empty()
                ? disk->inspection_.Start(repair ? DoctorMode::RECOVER : DoctorMode::CHECK)
                : disk->inspection_.CheckConnected(target);
        if (result != Status::SUCCESS) {
            return result == Status::CONFLICT ? Text("diskChanged") : Explain(result);
        }
        desktop.Refresh();
        return std::string{};
    };
    if (repair) {
        Confirm(
            desktop,
            Text("repair"),
            DisplayPath(disk->Path().filename()),
            Text("repairConfirm"),
            submit,
            true);
        return;
    }
    const bool connected = !target.empty();
    auto       title     = Text(connected ? "checkConnectedTitle" : "checkTitle");
    auto       form      = Form(title);
    if (connected) {
        Subject(*form, "icons/FolderOpen.svg", DisplayPath(disk->Path().stem()), target);
    }
    auto note = Box(*form, 10, true);
    Style(
        *note,
        {
            {"padding-horizontal", "14"},
            {  "padding-vertical", "16"},
            {     "corner-radius", "10"}
    });
    note->SetBackground(0xff242e3d);
    note->SetPhysicalBorder(1, 0xff324663);
    Art(*note, "icons/Info.svg", 16);
    auto copy = Paragraph(
        *note,
        connected ? Text("checkConnectedNote")
                  : Text("checkLead") + DisplayPath(disk->Path().stem()) + Text("checkEnd"));
    copy->SetTextColor(0xffbcd7ff);
    Grow(*copy);
    (void)Present(desktop, form, title, Text(connected ? "checkConnected" : "check"), submit);
}

/**
 * @brief Open cumulative measurements without closing or mutating the inspected disk.
 * @param desktop Active desktop.
 * @param report Consistent terminal counters.
 */
void ReportDialog(Desktop& desktop, const DoctorReport& report) {
    const auto title    = Text(desktop.disk_->Online() ? "doctorPrevious" : "doctorReport");
    auto       form     = Form(title);
    const bool complete = report.status_ == Status::SUCCESS && !report.protected_payloads_ &&
                          report.damaged_roots_ <= report.repaired_roots_;
    Subject(
        *form,
        complete ? "icons/ShieldCheckGreen.svg" : "icons/Warning.svg",
        DisplayPath(desktop.disk_->Path().filename()),
        complete                            ? Text("doctorDone")
        : report.status_ != Status::SUCCESS ? Explain(report.status_)
        : report.protected_payloads_        ? Text("doctorLimitedTitle")
                                            : Text("repairNeeded"));
    auto list   = Section(*form);
    auto metric = [&](const char* label, const std::string& value) {
        if (!list->GetChildren().empty()) {
            InsetRule(*list, 14);
        }
        auto row = Box(*list, 8, true);
        Style(
            *row,
            {
                {            "height", "29"},
                {"padding-horizontal", "14"}
        });
        Grow(*Line(*row, Text(label), 13, kQuiet));
        Line(*row, value);
    };
    metric("spaces", std::to_string(report.workspaces_));
    metric("files", std::to_string(report.files_));
    metric("snapshots", std::to_string(report.snapshots_));
    metric("pages", std::to_string(report.pages_));
    metric("doctorRecords", std::to_string(report.records_));
    metric("checked", Size(report.verified_bytes_));
    metric("protected", std::to_string(report.protected_payloads_));
    metric("damage", std::to_string(report.damaged_roots_));
    metric("repaired", std::to_string(report.repaired_roots_));
    metric("reuse", Size(report.reusable_bytes_));
    if (report.status_ != Status::SUCCESS) {
        Paragraph(*form, Text("doctorPartial"));
    }
    (void)Present(desktop, form, title, Text("done"), [] { return std::string{}; });
}

/**
 * @brief Show a single check and its actual accumulated measurement.
 * @param list Grouped checks.
 * @param icon Bundled glyph.
 * @param title Localized title key.
 * @param note Localized description key.
 * @param verified Whether a full successful scan backs the value.
 * @return Value label for progress updates without rebuilding the page.
 */
Label CheckRow(Group& list, const char* icon, const char* title, const char* note, bool verified) {
    if (!list.GetChildren().empty()) {
        InsetRule(list, 22);
    }
    auto row = Box(list, 16, true);
    Style(
        *row,
        {
            {            "height", "79"},
            {"padding-horizontal", "23"}
    });
    Art(*row, std::string("icons/") + icon + ".svg", 21);
    auto description = Box(*row);
    Grow(*description);
    Line(*description, Text(title), 15);
    Line(*description, Text(note), 13, kQuiet);
    auto result = Box(*row, 6, true);
    if (verified) {
        Art(*result, "icons/CircleCheckGreen.svg", 16);
    }
    return Line(*result, Text("doctorWait"), 13, verified ? kGreen : kQuiet);
}

/**
 * @brief Indicate when the results are incomplete or include unsupported payloads.
 * @param report Terminal measurements.
 * @param repair Whether recovery was requested.
 * @return Explanation shown next to the terminal status.
 */
std::string Outcome(const DoctorReport& report, bool repair) {
    if (report.damaged_roots_ > report.repaired_roots_ || report.status_ == Status::NEEDS_REPAIR) {
        return Text("doctorSuspicious");
    }
    if (report.status_ != Status::SUCCESS) {
        return Text("doctorPartial");
    }
    if (report.protected_payloads_) {
        return Text("doctorLimited");
    }
    return Text(repair ? "doctorRepaired" : "doctorSuccess");
}
}

/**
 * @brief Present offline inspection and recovery.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Doctor(Desktop& desktop, Group& body) {
    auto&      inspection = desktop.disk_->inspection_;
    const bool active     = desktop.Checking();
    const bool waiting    = inspection.Waiting();
    const bool running    = inspection.Active() && !waiting;
    const bool finished   = inspection.Finished() && !desktop.disk_->Online();
    const bool own        = running || finished;
    const auto report     = own ? inspection.Report() : DoctorReport{};
    const bool damaged =
        report.damaged_roots_ > report.repaired_roots_ || report.status_ == Status::NEEDS_REPAIR;
    const bool success   = finished && report.status_ == Status::SUCCESS && !damaged;
    const bool limited   = report.protected_payloads_ != 0;
    const bool connected = desktop.disk_->MountCount() != 0;
    const bool busy =
        !inspection.Active() &&
        (desktop.disk_->comparison_.Active() || desktop.disk_->Progress() == Maintenance::RUNNING ||
         desktop.disk_->directory_.Loading() || (!connected && desktop.disk_->Connection()));
    Style(
        body,
        {
            {"padding-horizontal", "24"},
            {  "padding-vertical", "11"},
            {    "padding-bottom",  "0"},
            {               "gap",  "4"}
    });
    auto heading = Heading(body, Text("doctor"));
    DiskSelector(desktop, *heading, true);
    auto content = Scroll(body, 0);
    content->SetAttribute("padding-right", "0");
    auto card = Box(*content, 20, true);
    Style(
        *card,
        {
            {            "height", "126"},
            {"padding-horizontal",  "26"},
            {     "corner-radius",  "16"}
    });
    const bool green   = success && !limited;
    const bool warning = finished && !green;
    card->SetBackgroundGradient(
        18,
        green     ? 0xff1d3938
        : warning ? 0xff392c20
                  : 0xff213655,
        green     ? 0xff202d32
        : warning ? 0xff28231f
                  : 0xff222a37);
    card->SetPhysicalBorder(1, green ? 0xff295047 : warning ? 0xff654a32 : 0xff33486b);
    auto icon = Box(*card);
    Style(
        *icon,
        {
            {          "width",     "68"},
            {         "height",     "68"},
            {  "corner-radius",     "34"},
            {    "align-items", "center"},
            {"justify-content", "center"}
    });
    icon->SetBackground(green ? 0xff1e4742 : warning ? 0xff4d3828 : 0xff2b4265);
    Art(*icon,
        green     ? "icons/ShieldCheckGreen.svg"
        : warning ? "icons/Warning.svg"
                  : "icons/ScanBlue.svg",
        42);
    auto words = Box(*card, 7);
    Grow(*words);
    const auto title = waiting    ? Text("checkDisconnecting")
                       : finished ? (damaged   ? Text("repairNeeded")
                                     : success ? Text(limited ? "doctorLimitedTitle" : "doctorDone")
                                               : Explain(report.status_))
                                  : Text("doctorCard");
    auto       headline = Line(*words, title, 21, 0xfff5f5f5);
    headline->SetAttribute("font-weight", "500");
    auto note = Paragraph(
        *words,
        finished    ? Outcome(report, inspection.Repairing())
        : waiting   ? Text("checkWait")
        : active    ? Text("doctorWorking")
        : connected ? Text("doctorWarning")
                    : Text("checkHint"));
    note->SetFontSize(14);
    note->SetTextColor(green ? 0xffafd4c5 : warning ? 0xffdec6a8 : 0xffafbed2);
    if (running) {
        auto stop = Act(
            *card,
            Text(inspection.Stopping() ? "doctorStopping" : "stop"),
            [&desktop, &inspection] {
                inspection.Cancel();
                desktop.Refresh();
            },
            kControl,
            "X");
        stop->SetAttribute("id", "doctor-stop");
        stop->SetEnabled(!inspection.Stopping());
    } else if (finished && !desktop.disk_->Online() && !damaged) {
        Act(
            *card,
            Text(inspection.Reconnect() ? "reopenDesktop" : "reopen"),
            [&desktop] {
                auto&      disk      = *desktop.disk_;
                const bool reconnect = disk.inspection_.Reconnect();
                const auto status    = disk.Open(disk.Path(), false);
                if (status != Status::SUCCESS) {
                    desktop.Refresh(
                        status == Status::CONFLICT ? Text("diskChanged") : Explain(status));
                    return;
                }
                desktop.Go(Page::SPACES);
                if (reconnect) {
                    OpenFolder(desktop, {});
                }
            },
            kAccent,
            "HardDrive")
            ->SetAttribute("id", "doctor-reopen");
    } else {
        auto check = Act(
            *card, Text("check"), [&desktop] { Start(desktop, false); }, kAccent, "ShieldCheck");
        check->SetAttribute("id", "doctor-check");
        check->SetEnabled(!active && !busy);
        check->SetOpacity(check->IsEnabled() ? 1.f : .47f);
    }
    if (busy) {
        auto banner = Box(*content, 9, true);
        Style(
            *banner,
            {
                {            "height", "47"},
                {"padding-horizontal", "16"},
                {     "corner-radius", "10"}
        });
        banner->SetBackground(0xff26211b);
        banner->SetPhysicalBorder(1, 0xff463626);
        Art(*banner, "icons/Warning.svg", 16);
        const auto message = Text(
            desktop.disk_->Progress() == Maintenance::RUNNING ? "maintenanceBusy"
            : desktop.disk_->Connection() && !connected       ? "changing"
                                                              : "doctorIdle");
        Grow(*Line(*banner, message, 13, 0xffeab967));
    }
    auto section = Box(*content, 8, true);
    Style(
        *section,
        {
            {"margin-top", "22"},
            {    "height", "47"}
    });
    Grow(*Line(*section, Text(finished ? "doctorReport" : "doctorList"), 15));
    if (inspection.Finished()) {
        Act(
            *section,
            Text(finished ? "detailsReport" : "doctorPrevious"),
            [&desktop, &inspection] { ReportDialog(desktop, inspection.Report()); },
            kControl,
            "FileText")
            ->SetAttribute("id", "doctor-report");
        if (finished && !success && !damaged && !active) {
            Act(
                *section,
                Text("checkAgain"),
                [&desktop] { Start(desktop, false); },
                kControl,
                "RefreshCw")
                ->SetAttribute("id", "doctor-retry");
        }
        if (damaged && !active) {
            Act(
                *section,
                Text("repair"),
                [&desktop] { Start(desktop, true); },
                kControl,
                "RefreshCw");
        }
    }
    auto checks = Section(*content);
    checks->SetBackground(0xff232323);
    checks->SetCornerRadius(13);
    checks->SetPhysicalBorder(1, 0xff303030);
    checks->SetAttribute("padding-top", "1");
    checks->SetAttribute("padding-bottom", "2");
    auto directory =
        CheckRow(*checks, "LayoutList", "doctorDirectory", "doctorDirectoryHint", success);
    auto history = CheckRow(*checks, "History", "doctorHistory", "doctorVersionsHint", success);
    auto contentBytes =
        CheckRow(*checks, "FileText", "contentCheck", "doctorContentHint", success && !limited);
    auto space = CheckRow(*checks, "Database", "doctorGC", "doctorGCHint", success);
    if (!own) {
        return;
    }
    auto update = [headline, note, directory, history, contentBytes, space, running](
                      const DoctorReport& progress) {
        if (running) {
            headline->SetText(
                Text("phase" + std::to_string(static_cast<unsigned>(progress.phase_))));
            auto detail = progress.workspace_.empty() ? std::string{} : progress.workspace_ + " · ";
            if (progress.total_bytes_ > 0 && progress.completed_bytes_ >= 0) {
                detail += Size(progress.completed_bytes_) + " / " + Size(progress.total_bytes_);
            } else {
                detail += Text("doctorRecords") + " · " + std::to_string(progress.records_);
            }
            note->SetText(detail);
        }
        directory->SetText(
            std::to_string(progress.workspaces_) + " " +
            Text(progress.workspaces_ == 1 ? "singleWorkspace" : "workspaceCount"));
        history->SetText(
            std::to_string(progress.snapshots_) + " " +
            Text(progress.snapshots_ == 1 ? "versionUnit" : "versionUnits"));
        contentBytes->SetText(Size(progress.verified_bytes_) + " " + Text("verifiedBytes"));
        space->SetText(Size(progress.reusable_bytes_) + " " + Text("reusableBytes"));
    };
    update(report);
    if (running) {
        desktop.update_inspection_ = std::move(update);
    }
}

}  // namespace XOS::PocketFolder
