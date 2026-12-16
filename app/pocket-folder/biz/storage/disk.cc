/**
 * @file disk.cc
 * @brief Guards exclusive creation, workspace lifetime and offline transitions.
 */

#include "disk.h"
#include "cache-policy.h"
#include "../history/version-log.h"
#include "../settings/files.h"
#include "../../platform/desktop.h"
#include <chrono>

namespace XOS::PocketFolder {

/**
 * @brief Resolve a storage or workspace scope independently of the display name.
 * @param name Empty for disk preferences.
 * @return Prefix for the local settings keys or empty on lookup failure.
 */
std::string Disk::Scope(const std::string& name) const {
    if (name.empty() || identity_.empty()) {
        return identity_;
    }
    std::int64_t id = 0;
    return volume_.WorkspaceId(name, id) == Status::SUCCESS
               ? identity_ + "workspace." + std::to_string(id) + "."
               : std::string{};
}

/**
 * @brief Match a stored color to a workspace identity, independent of its display name.
 * @param name Current workspace name.
 * @return Validated folder color with a blue fallback for older profiles.
 */
std::size_t Disk::Color(const std::string& name) {
    if (const auto found = colors_.find(name); found != colors_.end()) {
        return found->second;
    }
    const auto  scope = Scope(name);
    std::size_t index = 0;
    if (preferences_ && !scope.empty()) {
        auto value = preferences_->Get(scope + "color");
        if (value.empty()) {
            /* A previous preview stored the color after the branch index. */
            const auto legacy = preferences_->Get(scope + "icon");
            if (legacy.size() == 2) {
                value = legacy.substr(1);
            }
        }
        if (value.size() == 1 && value[0] >= '0' && value[0] < '0' + color_count_) {
            index = static_cast<std::size_t>(value[0] - '0');
        }
    }
    colors_.emplace(name, index);
    return index;
}

/**
 * @brief Release mounts before the catalog.
 */
Disk::~Disk() {
    comparison_.Drain();
    if (maintenance_.valid()) {
        maintenance_.wait();
        (void)PollMaintenance();
    }
    if (directory_.Loading()) {
        while (!directory_.Poll()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    (void)directory_.Close();
    mount_.reset();
    (void)Close();
}

/**
 * @brief Compare the backing file with the identity captured when opening it.
 * @return False for missing, replaced or inaccessible files.
 */
bool Disk::SameFile() const {
    return !identity_.empty() && Platform::DiskIdentity(path_) == identity_;
}

/**
 * @brief Exclusively create a file or attach a populated existing volume.
 * @param path Absolute host path.
 * @param create Reserve a new name without replacing existing bytes.
 * @return Typed host or catalog error.
 */
Status Disk::Open(const std::filesystem::path& path, bool create) {
    if (inspection_.Active()) {
        return Status::BUSY;
    }
    if (online_ || !path.is_absolute()) {
        return Status::INVALID_ARGUMENT;
    }
    if (inspection_.Finished() && (create || path != path_ || !SameFile())) {
        return Status::CONFLICT;
    }
    std::error_code error;
    if (create) {
        const auto reserved = Platform::Reserve(path);
        if (reserved != Status::SUCCESS) {
            return reserved;
        }
    } else {
        /* WorkspaceVolume::Open initializes missing files, which is unsafe for Open Existing. */
        if (!std::filesystem::is_regular_file(path, error)) {
            return error == std::errc::permission_denied ? Status::ACCESS_DENIED
                                                         : Status::NOT_FOUND;
        }
        if (std::filesystem::file_size(path, error) == 0 || error) {
            return Status::INVALID_ARGUMENT;
        }
    }

    summaries_.clear();
    colors_.clear();
    path_     = path;
    identity_ = Platform::DiskIdentity(path_);
    using Strata::Options;
    /*
     * Both settings resolve independently, including a persisted zero for Off.
     * Reopening recalculates automatic limits without overwriting manual choices.
     */
    const auto [files, metadata] = CachePolicies(Platform::PhysicalMemory());
    const auto budget            = [&](const CachePolicy& policy) {
        const auto value = preferences_ && !identity_.empty()
                               ? preferences_->Get(identity_ + policy.key_)
                               : std::string{};
        return policy.Bytes(value);
    };
    const auto cache = budget(files);
    const auto pages = budget(metadata);
    const bool manual =
        preferences_ && !identity_.empty() && preferences_->Get(identity_ + "gc") == "off";
    const auto status =
        volume_.Open(path_, cache, pages, manual ? 0 : Options::default_gc_interval_ms_);
    online_             = status == Status::SUCCESS;
    progress_           = Maintenance::IDLE;
    maintenance_result_ = Status::SUCCESS;
    return status;
}

/**
 * @brief Release the volume only after every mount has detached.
 * @return BUSY when clients still hold the volume.
 */
Status Disk::Close() {
    if (Busy()) {
        return Status::BUSY;
    }
    const auto released = directory_.Close();
    if (released != Status::SUCCESS) {
        return released;
    }
    const auto status = online_ ? volume_.Shutdown() : Status::SUCCESS;
    if (status == Status::SUCCESS) {
        summaries_.clear();
        online_ = false;
    }
    return status;
}

/**
 * @brief Borrow a mounted handle or open and close a temporary one.
 * @param name Existing workspace.
 * @param operation Synchronous operation that must not retain the handle.
 * @return First operation or shutdown error.
 */
Status Disk::Use(const std::string& name, const std::function<Status(Workspace&)>& operation) {
    if (!online_ || name.empty()) {
        return Status::NOT_OPEN;
    }
    summaries_.erase(name);
    if (auto* folder = directory_.Find(name)) {
        return directory_.Loading() ? Status::BUSY : operation(*folder);
    }

    Workspace  workspace;
    const auto opened = OpenSession(volume_, name, workspace, mount_ != nullptr);
    if (opened != Status::SUCCESS) {
        return opened;
    }
    const auto result = operation(workspace);
    const auto closed = CloseSession(workspace, mount_ != nullptr);
    return result == Status::SUCCESS ? closed : result;
}

/**
 * @brief Borrow a UI-thread summary until the next workspace operation.
 * @param name Workspace name.
 * @param status Detailed status on failure.
 * @return Borrowed summary or null for an unavailable workspace.
 */
const Summary* Disk::Describe(const std::string& name, Status& status) {
    if (online_ && !directory_.Find(name)) {
        if (auto found = summaries_.find(name); found != summaries_.end()) {
            status = Status::SUCCESS;
            return &found->second;
        }
    }

    Summary summary;
    summary.host_stamp_ = mount_ ? mount_->ChangeStamp(volume_, name) : 0;
    Strata::Space                 usage{};
    std::vector<Strata::Snapshot> history;
    status = Use(name, [&](Workspace& workspace) {
        auto result = workspace.GetVersionState(summary.changed_, summary.baseline_);
        if (result == Status::SUCCESS) {
            result = workspace.GetUsage(usage);
        }
        return result == Status::SUCCESS ? workspace.GetVersions(history) : result;
    });
    if (status != Status::SUCCESS) {
        return nullptr;
    }
    summary.bytes_ = usage.payload_;
    summary.count_ = history.size();
    summary.recent_.reserve(3);
    for (auto& version : history) {
        if (summary.recent_.size() == 3) {
            break;
        }
        summary.recent_.push_back({version.version_, version.time_, VersionCaption(version), {}});
    }
    return &summaries_.insert_or_assign(name, std::move(summary)).first->second;
}

/**
 * @brief Compare the displayed edit state against the active desktop session.
 * @param name Workspace to check.
 * @param displayed Last displayed edit state.
 * @param differences Net edit count if the workspace is active.
 * @return True if the state changed.
 */
bool Disk::EditsChanged(const std::string& name, bool displayed, std::int64_t& differences) {
    std::int64_t baseline = 0;
    Workspace    live;
    bool         edited = false;
    return volume_.ShareWorkspace(name, live) == Status::SUCCESS &&
           live.GetVersionState(edited, baseline, differences) == Status::SUCCESS &&
           edited != displayed;
}

/**
 * @brief Check only live engines so idle workspaces stay closed.
 * @param names Current home-page workspace names.
 * @return True if a refresh is needed.
 */
bool Disk::PollEdits(const std::vector<std::string>& names) {
    if (!MountCount() || names.empty() || directory_.Loading() || comparison_.Active()) {
        return false;
    }
    bool       refresh = false;
    const auto count   = std::min<std::size_t>(names.size(), 16);
    for (std::size_t i = 0; i < count; ++i) {
        cursor_ %= names.size();
        const auto& name  = names[cursor_++];
        const auto  found = summaries_.find(name);
        Workspace   live;
        const auto  status = volume_.ShareWorkspace(name, live);
        if (status == Status::NOT_FOUND) {
            continue;
        }
        bool         changed  = false;
        std::int64_t baseline = 0;
        if (status != Status::SUCCESS ||
            live.GetVersionState(changed, baseline) != Status::SUCCESS ||
            found == summaries_.end() || found->second.changed_ != changed ||
            found->second.baseline_ != baseline ||
            found->second.host_stamp_ != mount_->ChangeStamp(volume_, name)) {
            summaries_.erase(name);
            refresh = true;
        }
    }
    return refresh;
}

/**
 * @brief Check whether a canonical destination would enter a pending or live mount.
 * @param path Canonical absolute folder or host drive.
 * @return True if the path is covered by this disk.
 */
bool Disk::Covers(const std::filesystem::path& path) const {
    if (mount_) {
        const auto root    = HostPath(mount_->Target());
        const auto backing = HostPath(mount_->DriverTarget());
        for (auto parent = path; !parent.empty(); parent = parent.parent_path()) {
            std::error_code error;
            if (parent == root || parent == backing ||
                std::filesystem::equivalent(parent, root, error) ||
                (backing != root && std::filesystem::equivalent(parent, backing, error))) {
                return true;
            }
            if (parent == parent.root_path()) {
                break;
            }
        }
    }
    return false;
}

/**
 * @brief Publish the volume as a single folder.
 * @param target Reserved directory.
 * @param identity Optional identity of a new desktop folder.
 * @return Admission status.
 */
Status Disk::Attach(const std::string& target, const std::string& identity) {
    if (!online_ || Busy()) {
        return Status::BUSY;
    }
    auto       mount  = std::make_unique<Mount>();
    const auto result = mount->Start(volume_, target, identity);
    if (result == Status::SUCCESS) {
        summaries_.clear();
        mount_ = std::move(mount);
    }
    return result;
}

/**
 * @brief Request one bounded engine pass and wait for its result off the UI thread.
 * @return SUCCESS when admitted, BUSY while an earlier request is outstanding.
 */
Status Disk::StartMaintenance() {
    if (!online_) {
        return Status::NOT_OPEN;
    }
    if (maintenance_.valid() || inspection_.Active()) {
        return Status::BUSY;
    }
    try {
        maintenance_ = std::async(std::launch::async, [this] {
            bool more   = false;
            auto status = volume_.TriggerMaintenance();
            if (status == Status::SUCCESS) {
                status = volume_.WaitForMaintenance(&more);
            }
            return std::pair{status, more};
        });
    } catch (const std::exception&) {
        return Status::IO_ERROR;
    }
    progress_           = Maintenance::RUNNING;
    maintenance_result_ = Status::SUCCESS;
    return Status::SUCCESS;
}

/**
 * @brief Collect a completed maintenance request without blocking.
 * @return True exactly once after an admitted request has completed.
 */
bool Disk::PollMaintenance() {
    if (!maintenance_.valid() ||
        maintenance_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return false;
    }
    try {
        const auto [result, more] = maintenance_.get();
        maintenance_result_       = result;
        progress_                 = result != Status::SUCCESS ? Maintenance::FAILED
                                    : more                    ? Maintenance::MORE
                                                              : Maintenance::FINISHED;
    } catch (const std::exception&) {
        maintenance_result_ = Status::IO_ERROR;
        progress_           = Maintenance::FAILED;
    }
    return true;
}

/**
 * @brief Join completed services and propagate asynchronous failures.
 * @param result Receives the first driver error.
 * @return True if at least one service was removed.
 */
bool Disk::Poll(Status& result) {
    comparison_.Poll();
    if (comparison_.Active()) {
        return false;
    }
    bool changed = directory_.Poll();
    if (directory_.Loading()) {
        return false;
    }
    if (mount_ && mount_->PollStop(result)) {
        return changed;
    }
    if (mount_ && mount_->PollFolder(volume_, result)) {
        summaries_.clear();
        colors_.clear();
        changed = true;
    }
    if (mount_ && mount_->Done() && !mount_->Importing()) {
        auto status = mount_->Finish();
        summaries_.clear();
        mount_.reset();
        if (inspection_.Waiting()) {
            status = inspection_.Detached(status);
        }
        if (result == Status::SUCCESS) {
            result = status;
        }
        changed = true;
    }
    return changed;
}

}  // namespace XOS::PocketFolder
