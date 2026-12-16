/**
 * @file exit.cc
 * @brief Coordinate desktop ejection and storage shutdown across all open disks.
 */

#include "desktop.h"
#include "../dialog/modal.h"
#include "../../biz/settings/files.h"

namespace XOS::PocketFolder {

/**
 * @brief Show only the remaining connections and require explicit consent for force.
 * @param force True after normal ejection was refused due to an open handle.
 */
void Desktop::ConfirmExit(bool force) {
    const auto title = Text(force ? "exitForce" : "exitDisconnect");
    auto       form  = Form(title);
    Subject(
        *form,
        "icons/HardDrive.svg",
        Text(force ? "exitInUse" : "exit"),
        Text(force ? "exitWarning" : "exitHint"));
    std::string names;
    for (const auto& disk : disks_) {
        if (disk->Connection()) {
            if (!names.empty()) {
                names += "  ·  ";
            }
            names += DisplayPath(disk->Path().stem());
        }
    }
    Paragraph(*form, names)->SetTextColor(kInk);
    (void)Present(
        *this,
        form,
        title,
        title,
        [this, force] { return StartExit(force); },
        force,
        kDiskFormWidth);
}

/**
 * @brief Admit one quit request without interrupting work owned by the application.
 * @param force Whether the user has confirmed revoking open client handles.
 * @return Empty on admission or an actionable error for the active form.
 */
std::string Desktop::StartExit(bool force) {
    for (const auto& disk : disks_) {
        auto* connection = disk->Connection();
        if (exiting_ || disk->Working() || (connection && connection->Ejecting())) {
            return Text("exitBusy");
        }
    }
    after_disconnect_ = {};
    exiting_          = true;
    forcing_          = force;
    exit_status_      = Status::SUCCESS;
    host_->GetRoot()->SetEnabled(false);
    window_->SetTitle(Text("exitWaiting"));
    for (const auto& disk : disks_) {
        if (auto* connection = disk->Connection()) {
            const auto status = connection->RequestStop(force);
            if (status != Status::SUCCESS) {
                exit_status_ = status;
                break;
            }
        }
    }
    return {};
}

/**
 * @brief Wait for all accepted detachments and final flushes before releasing storage.
 */
void Desktop::PollExit() {
    bool waiting   = false;
    bool connected = false;
    for (const auto& disk : disks_) {
        Status result = Status::SUCCESS;
        if (draining_) {
            (void)disk->PollMaintenance();
            (void)disk->inspection_.Poll();
        }
        const bool transferring = disk->directory_.Loading();
        (void)disk->Poll(result);
        if (draining_) {
            waiting = waiting || disk->Working();
            if (result == Status::SUCCESS && transferring && !disk->directory_.Loading() &&
                disk->directory_.Transferred()) {
                result = disk->directory_.TransferResult();
            }
        }
        if (result != Status::SUCCESS &&
            (exit_status_ == Status::SUCCESS || exit_status_ == Status::BUSY)) {
            exit_status_ = result;
        }
        if (auto* mount = disk->Connection()) {
            connected = true;
            waiting   = waiting || mount->Ejecting() ||
                        mount->State() == Strata::Platform::MountState::STOPPING;
        }
    }
    if (waiting) {
        return;
    }
    const bool drained = draining_;
    draining_          = false;
    exiting_           = false;
    host_->GetRoot()->SetEnabled(true);
    window_->SetTitle(Text("app"));
    if (exit_status_ == Status::SUCCESS && (drained || !connected)) {
        if (CanClose()) {
            window_->Close();
        }
        return;
    }

    Platform::Raise(*window_);
    Refresh(Explain(exit_status_ == Status::SUCCESS ? Status::BUSY : exit_status_));
#ifdef __APPLE__
    if (!drained && !forcing_ && connected && exit_status_ == Status::BUSY && Owner() == window_) {
        ConfirmExit(true);
    }
#endif
}

}  // namespace XOS::PocketFolder
