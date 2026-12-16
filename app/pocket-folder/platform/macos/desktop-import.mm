/**
 * @file desktop-import.mm
 * @brief Adopt folders created beside workspace links without following host aliases.
 */

#include "../desktop-folder.h"
#include "../finder-import.h"
#include <common/strings/utf8.h>
#include <components/strata/fs/dev-cxx.h>
#include <algorithm>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#include <uuid/uuid.h>

namespace XOS::PocketFolder::Platform {

using Status = Strata::Dev::Status;

namespace {

/** @brief Close one pinned entry on every error path, including failed directory walks. */
struct Descriptor {
    explicit Descriptor(int fd) : fd_(fd) {
    }

    ~Descriptor() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    Descriptor(const Descriptor&)            = delete;
    Descriptor& operator=(const Descriptor&) = delete;

    int fd_;
};

/**
 * @brief Enumerate an independent cursor so later scans do not inherit its end offset.
 * @param fd Directory descriptor retained by the caller.
 * @param visit Receives the child name and lstat information before any open.
 * @return The first traversal or visitor failure.
 */
template <class Visitor>
Status Walk(int fd, const Visitor& visit) {
    const int cursor = openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (cursor < 0) {
        return Status::IO_ERROR;
    }
    std::unique_ptr<DIR, decltype(&closedir)> stream(fdopendir(cursor), closedir);
    if (!stream) {
        close(cursor);
        return Status::IO_ERROR;
    }
    for (;;) {
        errno             = 0;
        const auto* entry = readdir(stream.get());
        if (!entry) {
            return errno ? Status::IO_ERROR : Status::SUCCESS;
        }
        const std::string name(entry->d_name);
        if (name == "." || name == "..") {
            continue;
        }
        struct stat info{};
        if (fstatat(fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW)) {
            return Status::CONFLICT;
        }
        const auto result = visit(name, info);
        if (result != Status::SUCCESS) {
            return result;
        }
    }
}

/** @brief Keep nanosecond precision when sampling a local directory. */
std::int64_t Modified(const struct stat& info) {
    return info.st_mtimespec.tv_sec * 1000000000LL + info.st_mtimespec.tv_nsec;
}

/** @brief Require the same entry and content metadata before and after reading it. */
bool Unchanged(int fd, const struct stat& before) {
    struct stat after{};
    return !fstat(fd, &after) && before.st_ino == after.st_ino && before.st_dev == after.st_dev &&
           before.st_size == after.st_size && before.st_mode == after.st_mode &&
           before.st_ctimespec.tv_sec == after.st_ctimespec.tv_sec &&
           before.st_ctimespec.tv_nsec == after.st_ctimespec.tv_nsec &&
           before.st_mtimespec.tv_sec == after.st_mtimespec.tv_sec &&
           before.st_mtimespec.tv_nsec == after.st_mtimespec.tv_nsec;
}

/**
 * @brief Stream a regular file into an exclusive destination using a shared bounded buffer.
 * @param fd Pinned input.
 * @param size Original byte count.
 * @param workspace Private destination workspace.
 * @param path Absolute volume path.
 * @param buffer Reusable transfer buffer for this tree.
 * @param mode Low permission bits for an exclusively created file.
 * @return First incomplete read, write or close error.
 */
Status CopyBytes(
    int                         fd,
    off_t                       size,
    Strata::Dev::Workspace&     workspace,
    const std::string&          path,
    std::vector<unsigned char>& buffer,
    int                         mode = 0644) {
    Strata::Dev::File file(workspace);
    auto              status = file.Open(path, O_WRONLY | O_CREAT | O_EXCL, mode);
    while (status == Status::SUCCESS && size > 0) {
        const auto count = read(fd, buffer.data(), std::min<off_t>(size, buffer.size()));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return Status::CONFLICT;
        }
        const auto  length  = static_cast<std::size_t>(count);
        std::size_t written = 0;
        status              = file.Write(std::span(buffer.data(), length), written);
        if (status == Status::SUCCESS && written != length) {
            return Status::IO_ERROR;
        }
        size -= count;
    }
    return status == Status::SUCCESS ? file.Close() : status;
}

/**
 * @brief Stage local reads before acquiring the workspace transaction lock. A failed batch
 * rolls back its names, contents and open handles together. The caller retains the originals.
 */
class FinderBatch final {
public:

    /** @brief Retain the directory lease and exclude the underlying volume at every depth. */
    FinderBatch(Strata::Dev::Workspace& workspace, const struct stat& backing)
        : workspace_(workspace), backing_(backing), buffer_(4 * 1024 * 1024) {
        entries_.reserve(kMaxEntries);
    }

    /** @brief Publish complete entries only. Never open an existing file for replacement. */
    Status Commit() {
        if (entries_.empty()) {
            return Status::SUCCESS;
        }
        const auto result = workspace_.Native().Batch([&](Strata::Volume& volume) {
            for (const auto& entry : entries_) {
                if (entry.folder_) {
                    if (volume.Mkdir(entry.path_) < 0) {
                        return -1;
                    }
                    continue;
                }
                const int fd = volume.Open(entry.path_, O_WRONLY | O_CREAT | O_EXCL, entry.mode_);
                if (fd < 0 ||
                    (entry.size_ && volume.Write(fd, buffer_.data() + entry.offset_, entry.size_) !=
                                        static_cast<std::int64_t>(entry.size_)) ||
                    volume.Close(fd) < 0) {
                    return -1;
                }
            }
            return 0;
        });
        if (result < 0) {
            return Strata::Dev::Detail::Failure();
        }
        entries_.clear();
        used_ = 0;
        return Status::SUCCESS;
    }

    /** @brief Queue one pinned host item or stream a larger file as its own transaction. */
    Status Add(int fd, const struct stat& info, const std::string& path) {
        if (info.st_dev == backing_.st_dev && info.st_ino == backing_.st_ino) {
            return Status::INVALID_ARGUMENT;
        }
        const bool folder = S_ISDIR(info.st_mode);
        const auto size   = folder ? 0 : static_cast<std::size_t>(info.st_size);
        if (entries_.size() == kMaxEntries || size > buffer_.size() - used_) {
            if (const auto status = Commit(); status != Status::SUCCESS) {
                return status;
            }
        }
        if (size > buffer_.size()) {
            Status     status = Status::SUCCESS;
            const auto result = workspace_.Native().Batch([&](Strata::Volume&) {
                status =
                    CopyBytes(fd, info.st_size, workspace_, path, buffer_, info.st_mode & 0777);
                if (status == Status::SUCCESS && !Unchanged(fd, info)) {
                    status = Status::CONFLICT;
                }
                return status == Status::SUCCESS ? 0 : -1;
            });
            return result < 0 && status == Status::SUCCESS ? Strata::Dev::Detail::Failure()
                                                           : status;
        }

        for (std::size_t offset = 0; offset < size;) {
            const auto count = read(fd, buffer_.data() + used_ + offset, size - offset);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                return Status::CONFLICT;
            }
            offset += static_cast<std::size_t>(count);
        }
        entries_.push_back({path, used_, size, info.st_mode & 0777, folder});
        used_ += size;
        return Status::SUCCESS;
    }

private:

    /** @brief Limit metadata growth even when every input is empty. */
    static constexpr std::size_t kMaxEntries = 256;

    /** @brief Refer to the shared byte arena by offset so a batch needs no per-file buffer. */
    struct Entry {
        std::string path_;
        std::size_t offset_;
        std::size_t size_;
        int         mode_;
        bool        folder_;
    };

    Strata::Dev::Workspace&    workspace_;
    const struct stat&         backing_;
    std::vector<unsigned char> buffer_;
    std::vector<Entry>         entries_;
    std::size_t                used_ = 0;
};

/**
 * @brief Traverse a pinned local tree without following links or crossing devices.
 * @param fd Pinned source directory.
 * @param device File system on which the selection started.
 * @param prefix Absolute destination prefix, empty for the workspace root.
 * @param visit Callback invoked for a directory before its children.
 * @return First incomplete or conflicting item.
 */
template <class Visitor>
Status VisitTree(int fd, dev_t device, const std::string& prefix, const Visitor& visit) {
    return Walk(fd, [&](const std::string& name, const struct stat& info) {
        const bool folder = S_ISDIR(info.st_mode);
        if (info.st_dev != device || (!folder && !S_ISREG(info.st_mode)) ||
            name.find('\\') != name.npos || !Common::IsValidUtf8(name)) {
            return Status::INVALID_ARGUMENT;
        }
        const auto path = prefix + "/" + name;
        if (path.size() >= PATH_MAX) {
            return Status::TOO_LARGE;
        }
        const int  flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | (folder ? O_DIRECTORY : O_NONBLOCK);
        Descriptor child(openat(fd, name.c_str(), flags));
        if (child.fd_ < 0 || !Unchanged(child.fd_, info)) {
            return Status::CONFLICT;
        }
        auto status = visit(child.fd_, info, path);
        if (folder && status == Status::SUCCESS) {
            status = VisitTree(child.fd_, device, path, visit);
        }
        return status == Status::SUCCESS && !Unchanged(child.fd_, info) ? Status::CONFLICT : status;
    });
}

}  // namespace

/**
 * @brief Import Finder selections on the directory worker, outside the mounted protocol.
 * @details Reject the active driver before entering any transaction. Reading it under
 * the workspace mutex would reenter the same volume through a second server thread.
 */
Status ImportFinderItems(
    Strata::Dev::Workspace&                   workspace,
    const std::string&                        folder,
    const std::vector<std::filesystem::path>& sources,
    const std::filesystem::path&              backing,
    const std::filesystem::path&              driver) {
    struct stat volume{}, mount{};
    if (sources.empty() || folder.empty() || folder.front() != '/') {
        return Status::INVALID_ARGUMENT;
    }
    if (stat(backing.c_str(), &volume) || (!driver.empty() && stat(driver.c_str(), &mount))) {
        return Status::IO_ERROR;
    }
    FinderBatch batch(workspace, volume);
    const auto  visit = [&](int fd, const struct stat& info, const std::string& path) {
        return batch.Add(fd, info, path);
    };
    for (const auto& source : sources) {
        const auto name = source.filename().string();
        if (!source.is_absolute() || name.empty() || name == "." || name == ".." ||
            name.find('\\') != name.npos || !Common::IsValidUtf8(name)) {
            return Status::INVALID_ARGUMENT;
        }
        struct stat info{};
        if (lstat(source.c_str(), &info)) {
            return Status::IO_ERROR;
        }
        const bool directory = S_ISDIR(info.st_mode);
        if ((!directory && !S_ISREG(info.st_mode)) ||
            (!driver.empty() && info.st_dev == mount.st_dev)) {
            return Status::INVALID_ARGUMENT;
        }
        const int flags =
            O_RDONLY | O_CLOEXEC | O_NOFOLLOW | (directory ? O_DIRECTORY : O_NONBLOCK);
        Descriptor    input(open(source.c_str(), flags));
        struct statfs host{};
        if (input.fd_ < 0 || fstatfs(input.fd_, &host)) {
            return Status::ACCESS_DENIED;
        }
        if (!(host.f_flags & MNT_LOCAL)) {
            return Status::UNSUPPORTED;
        }
        if (!Unchanged(input.fd_, info)) {
            return Status::CONFLICT;
        }
        const auto path   = folder == "/" ? "/" + name : folder + "/" + name;
        auto       status = visit(input.fd_, info, path);
        if (directory && status == Status::SUCCESS) {
            status = VisitTree(input.fd_, info.st_dev, path, visit);
        }
        if (status != Status::SUCCESS || !Unchanged(input.fd_, info)) {
            return status == Status::SUCCESS ? Status::CONFLICT : status;
        }
    }
    return batch.Commit();
}

/**
 * @brief Collect real folders only. A failed source is retried after a rename or replacement.
 * @param drain Admit unfinished Finder names as well when disconnecting.
 * @return First enumeration error.
 */
Status DesktopFolder::Scan(bool drain) {
    struct stat parent{};
    if (fstat(directory_, &parent)) {
        return Status::IO_ERROR;
    }
    waiting_.clear();
    return Walk(directory_, [&](const std::string& name, const struct stat& info) {
        if (name.front() == '.' || !S_ISDIR(info.st_mode) || info.st_dev != parent.st_dev ||
            name.find('\\') != name.npos || !Common::IsValidUtf8(name) ||
            name.find_first_not_of(' ') == name.npos ||
            std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; })) {
            return Status::SUCCESS;
        }
        auto rejected = rejected_.find(name);
        if (rejected == rejected_.end() || rejected->second != info.st_ino) {
            // Finder enters inline rename after mkdir. Avoid replacing its provisional folder.
            if (!drain && std::chrono::steady_clock::now() < rename_until_ &&
                (name.starts_with("未命名文件夹") || name.starts_with("untitled folder"))) {
                scan_after_ = rename_until_;
            } else {
                waiting_.push_back({name, info.st_ino});
            }
        }
        return Status::SUCCESS;
    });
}

/**
 * @brief Include unsampled folders when Finder creates one just before application quit.
 * @return True when an import must be drained before disconnecting.
 */
bool DesktopFolder::Pending() {
    return Importing() || !waiting_.empty() || (Scan(true) == Status::SUCCESS && !waiting_.empty());
}

/**
 * @brief Exchange the source with a workspace link. Never remove a nonempty original.
 * @param name Source folder and final catalog name.
 * @param inode Local directory identity captured before import.
 * @return Commit status. An existing desktop backup is never overwritten.
 */
Status DesktopFolder::Publish(const std::string& name, std::uint64_t inode) {
    struct stat current{};
    if (fstatat(directory_, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) ||
        !S_ISDIR(current.st_mode) || current.st_ino != inode ||
        Modified(current) != active_.modified_) {
        return Status::CONFLICT;
    }
    Descriptor parent(openat(directory_, "..", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (parent.fd_ < 0) {
        return Status::IO_ERROR;
    }
    const auto  target = backing_ + "/" + name;
    const auto  stem   = name.size() <= 230 ? name : "PocketFolder";
    std::string backup;
    for (int i = 1; i <= 999; ++i) {
        backup = stem + " (Original" + (i == 1 ? "" : " " + std::to_string(i)) + ")";
        if (!symlinkat(target.c_str(), parent.fd_, backup.c_str())) {
            break;
        }
        if (errno != EEXIST || i == 999) {
            return Status::IO_ERROR;
        }
    }
    struct stat link{};
    if (fstatat(parent.fd_, backup.c_str(), &link, AT_SYMLINK_NOFOLLOW) || !S_ISLNK(link.st_mode)) {
        return Status::CONFLICT;
    }
    const auto matches = [&](int fd, const std::string& item, std::uint64_t id) {
        struct stat entry{};
        return !fstatat(fd, item.c_str(), &entry, AT_SYMLINK_NOFOLLOW) && entry.st_ino == id;
    };
    const auto swap = [&] {
        return !renameatx_np(directory_, name.c_str(), parent.fd_, backup.c_str(), RENAME_SWAP);
    };
    const bool exchanged = matches(directory_, name, inode) && swap();
    Status     result    = Status::CONFLICT;
    if (exchanged && matches(parent.fd_, backup, inode) && Protect(name, link.st_ino, true)) {
        result = volume_->RenameWorkspace(staging_, name);
        if (result == Status::SUCCESS) {
            links_[name] = link.st_ino;
            if (matches(parent.fd_, backup, inode) &&
                unlinkat(parent.fd_, backup.c_str(), AT_REMOVEDIR)) {
                original_ = backup;
            }
            return result;
        }
        (void)Protect(name, link.st_ino, false);
    }
    if (exchanged && Owns(name, link.st_ino) && matches(parent.fd_, backup, inode)) {
        (void)swap();
    }
    if (matches(parent.fd_, backup, link.st_ino)) {
        unlinkat(parent.fd_, backup.c_str(), 0);
    }
    return result;
}

/**
 * @brief Finish only the transaction started by this session.
 * @param volume Live catalog pinned for the entire copy.
 * @return First copy or publication error.
 */
Status DesktopFolder::FinishImport(Strata::Dev::WorkspaceVolume& volume) {
    Status result = Status::IO_ERROR;
    try {
        result = worker_.get();
    } catch (const std::exception&) {
        result = Status::IO_ERROR;
    }
    std::int64_t id = 0;
    const bool   ours =
        staging_id_ && volume.WorkspaceId(staging_, id) == Status::SUCCESS && id == staging_id_;
    if (result == Status::SUCCESS) {
        result = ours ? Publish(active_.name_, active_.inode_) : Status::CONFLICT;
    }
    if (result != Status::SUCCESS) {
        if (ours) {
            const auto removed = volume.DeleteWorkspace(staging_);
            if (removed != Status::SUCCESS) {
                result = removed;
            }
        }
        if (result == Status::CONFLICT && retries_ < 3) {
            ++retries_;
            scan_after_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(800);
        } else {
            rejected_[active_.name_] = active_.inode_;
            retries_                 = 0;
        }
    } else {
        retries_ = 0;
    }
    staging_.clear();
    volume_ = nullptr;
    return result;
}

/**
 * @brief Debounce Finder creation and rename events. Idle ticks read only the parent stamp.
 * @param volume Mounted workspace catalog.
 * @param result Receives a failure once per attempted source.
 * @return True when a new workspace or an actionable error should be displayed.
 */
bool DesktopFolder::Poll(Strata::Dev::WorkspaceVolume& volume, Status& result) {
    using namespace std::chrono_literals;
    if (Importing()) {
        if (worker_.wait_for(0ms) != std::future_status::ready) {
            return false;
        }
        const auto status = FinishImport(volume);
        if (status == Status::CONFLICT && retries_) {
            return false;
        }
        if (result == Status::SUCCESS) {
            result = status;
        }
        return true;
    }
    struct stat parent{};
    if (fstat(directory_, &parent)) {
        result = Status::IO_ERROR;
        return true;
    }
    const auto now   = std::chrono::steady_clock::now();
    const auto stamp = Modified(parent);
    if (stamp != modified_) {
        modified_     = stamp;
        scan_after_   = now + 600ms;
        rename_until_ = now + 6s;
    }
    if (scan_after_ != decltype(scan_after_){} && now >= scan_after_) {
        scan_after_       = {};
        const auto status = Scan(false);
        if (status != Status::SUCCESS) {
            waiting_.clear();
            result = status;
            return true;
        }
    }
    if (waiting_.empty()) {
        return false;
    }
    active_ = std::move(waiting_.back());
    waiting_.pop_back();
    uuid_t uuid;
    uuid_generate_random(uuid);
    char token[37]{};
    uuid_unparse_lower(uuid, token);
    staging_    = std::string(".pocket-import-") + token;
    staging_id_ = 0;
    volume_     = &volume;
    try {
        worker_ = std::async(std::launch::async, [this, &volume] {
            const auto& name = active_.name_;
            Descriptor  source(
                openat(directory_, name.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
            struct stat info{};
            if (source.fd_ < 0 || fstat(source.fd_, &info) || info.st_ino != active_.inode_) {
                return Status::CONFLICT;
            }
            active_.modified_     = Modified(info);
            std::int64_t existing = 0;
            auto         status   = volume.WorkspaceId(name, existing);
            if (status != Status::NOT_FOUND) {
                return status == Status::SUCCESS ? Status::ALREADY_EXISTS : status;
            }
            Strata::Dev::Workspace workspace;
            /*
             * Only the private copy can defer publication. No Finder handle sees these writes
             * until Shutdown has sealed the group and FinishImport publishes the workspace.
             */
            Strata::Options options;
            options.metadata_backend_ = Strata::MetadataBackend::LOG;
            options.log_wal_          = true;
            status                    = volume.CreateWorkspace(staging_, workspace, options);
            if (status != Status::SUCCESS) {
                return status;
            }
            status = volume.WorkspaceId(staging_, staging_id_);
            if (status == Status::SUCCESS) {
                std::vector<unsigned char> buffer(1024 * 1024);
                status = VisitTree(
                    source.fd_,
                    info.st_dev,
                    "",
                    [&](int fd, const struct stat& item, const std::string& path) {
                        return S_ISDIR(item.st_mode)
                                   ? workspace.CreateDirectory(path)
                                   : CopyBytes(fd, item.st_size, workspace, path, buffer);
                    });
            }
            const auto closed = workspace.Shutdown();
            if (status == Status::SUCCESS && !Unchanged(source.fd_, info)) {
                return Status::CONFLICT;
            }
            return status == Status::SUCCESS ? closed : status;
        });
    } catch (const std::system_error&) {
        staging_.clear();
        volume_ = nullptr;
        result  = Status::IO_ERROR;
        return true;
    }
    return false;
}

}  // namespace XOS::PocketFolder::Platform
