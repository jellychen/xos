/**
 * @file directory.cc
 * @brief Keeps the storage scan outside native layout and scroll callbacks.
 */

#include "directory.h"

namespace XOS::PocketFolder {

/**
 * @brief Join the outstanding enumeration before releasing its workspace lease.
 */
Directory::~Directory() {
    if (task_.valid()) {
        task_.wait();
        (void)Poll();
    }
    (void)Close();
}

/**
 * @brief Launch one read on a previously acquired session.
 * @param volume Catalog owner.
 * @param mounted Existing mount, if any.
 * @param name Workspace name.
 * @param path Absolute directory path.
 * @param version Snapshot identifier or zero for live content.
 */
void Directory::Start(
    Volume&            volume,
    Mount*             mounted,
    const std::string& name,
    const std::string& path,
    std::int64_t       version) {
    if (Attach(volume, mounted, name) != Status::SUCCESS) {
        return;
    }
    if (!version) {
        live_path_  = path;
        host_stamp_ = mounted ? mounted->ChangeStamp(volume, name) : 0;
    }
    try {
        task_ = std::async(std::launch::async, [this, path, version] {
            return version ? workspace_->At(version).List(path, names_)
                           : workspace_->List(path, names_);
        });
    } catch (const std::system_error&) {
        status_ = Status::IO_ERROR;
    }
}

/**
 * @brief Bind a reader for either a directory listing or a direct historical preview.
 * @param volume Catalog owner.
 * @param mounted Active desktop service, when present.
 * @param name Workspace containing the file.
 * @return Admission status.
 */
Status Directory::Attach(Volume& volume, Mount* mounted, const std::string& name) {
    const auto result = Close();
    if (result != Status::SUCCESS) {
        return result;
    }
    transfer_result_ = Status::SUCCESS;
    name_            = name;
    owned_           = std::make_unique<Workspace>();
    mounted_         = mounted != nullptr;
    status_          = OpenSession(volume, name, *owned_, mounted_);
    if (status_ != Status::SUCCESS) {
        owned_.reset();
        return status_;
    }
    workspace_         = owned_.get();
    lease_             = std::make_shared<Lease>();
    lease_->workspace_ = workspace_;
    return Status::SUCCESS;
}

/**
 * @brief Run a host transfer under the existing lease and publish a fresh listing.
 * @param path Directory to enumerate after completion, or empty for a preview export.
 * @param version Historical view or zero for the live tree.
 * @param operation Worker callback using only the leased workspace and captured values.
 * @return Admission status.
 */
Status Directory::Transfer(
    const std::string&                path,
    std::int64_t                      version,
    std::function<Status(Workspace&)> operation) {
    if (Loading()) {
        return Status::BUSY;
    }
    if (!workspace_ || !operation) {
        return Status::NOT_OPEN;
    }
    transfer_result_ = Status::SUCCESS;
    try {
        task_ =
            std::async(std::launch::async, [this, path, version, operation = std::move(operation)] {
                transfer_result_ = operation(*workspace_);
                if (path.empty()) {
                    return transfer_result_;
                }
                return version ? workspace_->At(version).List(path, names_)
                               : workspace_->List(path, names_);
            });
        transferred_ = true;
    } catch (const std::system_error&) {
        return Status::IO_ERROR;
    }
    return Status::SUCCESS;
}

/**
 * @brief Coalesce host writes into a single scan. Sample before the scan so a racing write is
 * retried.
 * @param volume Mounted catalog owner.
 * @param mount Active desktop connection.
 * @param name Workspace on screen.
 * @param path Directory on screen.
 * @return True after starting one scan without changing the published list.
 */
bool Directory::CheckChanges(
    const Volume&      volume,
    const Mount&       mount,
    const std::string& name,
    const std::string& path) {
    if (Loading() || !workspace_ || live_path_.empty() || name != name_ || path != live_path_) {
        return false;
    }
    const auto stamp = mount.ChangeStamp(volume, name);
    if (stamp == host_stamp_) {
        return false;
    }
    try {
        task_ = std::async(
            std::launch::async, [this, path] { return workspace_->List(path, incoming_); });
    } catch (const std::system_error&) {
        return false;
    }
    host_stamp_ = stamp;
    refreshing_ = true;
    return true;
}

/**
 * @brief Publish completed enumeration on the UI thread.
 * @return True once when the result becomes visible.
 */
bool Directory::Poll() {
    if (!Loading() || task_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        return false;
    }
    try {
        status_ = task_.get();
    } catch (const std::exception&) {
        if (transferred_) {
            transfer_result_ = Status::IO_ERROR;
        }
        status_ = Status::IO_ERROR;
    }
    if (std::exchange(refreshing_, false)) {
        names_.swap(incoming_);
        std::vector<std::string>().swap(incoming_);
        refreshed_ = status_ == Status::SUCCESS;
    }
    return true;
}

/**
 * @brief Create a read visitor bound to this exact directory attachment.
 * @return A worker-safe runner or an empty function during a scan or after detach.
 */
Directory::Reader Directory::Borrow() const {
    if (Loading() || !lease_ || status_ != Status::SUCCESS) {
        return {};
    }
    return [lease = lease_](const std::function<void(Workspace&)>& read) {
        std::lock_guard guard(lease->mutex_);
        if (!lease->workspace_ || !read) {
            return false;
        }
        read(*lease->workspace_);
        return true;
    };
}

/**
 * @brief Release the directory session outside active input callbacks.
 * @return BUSY while an enumeration is in progress.
 */
Status Directory::Close() {
    if (Loading()) {
        return Status::BUSY;
    }
    if (auto lease = std::move(lease_)) {
        std::lock_guard guard(lease->mutex_);
        lease->workspace_ = nullptr;
    }
    if (owned_) {
        const auto closed = CloseSession(*owned_, mounted_);
        if (closed != Status::SUCCESS) {
            return closed;
        }
        owned_.reset();
    }
    transferred_ = false;
    workspace_   = nullptr;
    name_.clear();
    live_path_.clear();
    refreshed_  = false;
    host_stamp_ = 0;
    std::vector<std::string>().swap(names_);
    return Status::SUCCESS;
}

}  // namespace XOS::PocketFolder
