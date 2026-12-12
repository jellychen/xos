/**
 * @file file-system.cc
 * @brief Routes virtual lookups through local directory and archive mounts.
 */

#include "file-system.h"
#include "mount.h"
#include "path.h"
#include "common/files/enumerator.h"
#include "common/files/util.h"

#include <algorithm>
#include <iterator>
#include <set>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace XOS::Rof {
namespace {

/**
 * @brief Keep native synchronization private to the backend that owns the mount table.
 * @return Singleton lock held only during registry access, never during file I/O.
 */
std::shared_mutex& RegistryMutex() {
    static std::shared_mutex mutex;
    return mutex;
}

/**
 * @brief Convert a public virtual path to the absolute spelling used by the mount registry.
 * @param path Virtual path with an optional leading slash.
 * @return Owned generic UTF-8 spelling. An empty input remains invalid.
 */
std::u8string GetVirtualPath(const std::filesystem::path& path) {
    auto utf8 = path.generic_u8string();
    if (!utf8.empty() && !utf8.starts_with(u8'/')) {
        utf8.insert(utf8.begin(), u8'/');
    }
    return utf8;
}

/**
 * @brief Detect a valid absolute mount or lookup path.
 * @param path Generic UTF-8 virtual path.
 * @return True for the virtual root or a root-relative ordinary path.
 */
bool IsVirtualPath(std::string_view path) noexcept {
    return path == "/" || (path.starts_with('/') && Detail::IsRelativePath(path.substr(1)));
}

/**
 * @brief Construct the component prefix selecting all descendants of a virtual directory.
 * @param path Validated virtual path.
 * @return Prefix ending in a single forward slash.
 */
std::string DirectoryPrefix(std::string_view path) {
    std::string prefix(path);
    if (prefix != "/") {
        prefix += '/';
    }
    return prefix;
}

/**
 * @brief Check whether a path exists as a directory in the virtual mount hierarchy.
 * @param mounts Current mount table or a snapshot.
 * @param path Validated absolute virtual path.
 * @return True for the virtual root or an ancestor of a more specific mount.
 */
bool IsVirtualDirectory(const Detail::MountTable& mounts, std::string_view path) {
    if (path == "/") {
        return true;
    }
    const auto prefix = DirectoryPrefix(path);
    const auto next   = mounts.lower_bound(prefix);
    return next != mounts.end() && next->first.starts_with(prefix);
}

/**
 * @brief Create attributes for a directory supplied by the mount hierarchy.
 * @param path Absolute virtual directory.
 * @return Owned basename and directory flag.
 */
FileInfo VirtualDirectoryInfo(std::string_view path) {
    return {.name_ = std::string(Detail::BaseName(path)), .modified_ = {}, .is_directory_ = true};
}

/**
 * @brief Resolve a local lookup within the registered canonical root.
 * @param root Canonical native directory stored by the mount.
 * @param path Validated UTF-8 relative path.
 * @return Canonical candidate path or a filesystem or boundary error.
 */
Result<std::filesystem::path> ResolveLocal(
    const std::filesystem::path& root,
    std::string_view             path) {
    namespace fs = std::filesystem;

    // Canonicalizing the whole candidate keeps links to external directories out of the mount.
    std::error_code error;
    auto resolved = fs::canonical(path.empty() ? root : root / Detail::PathFromUtf8(path), error);
    if (error) {
        return Result<fs::path>::Failure(error);
    }
    if (!Detail::ContainsPath(root, resolved)) {
        return Result<fs::path>::Failure(std::make_error_code(std::errc::permission_denied));
    }
    return Result<fs::path>::Success(std::move(resolved));
}

/**
 * @brief Convert the platform filesystem clock to wall-clock milliseconds.
 * @tparam Clock Filesystem clock, which can expose conversions through system or UTC time.
 * @tparam Duration Tick duration of the native timestamp.
 * @param time Native timestamp reported by a local filesystem.
 * @return Timestamp expressed as Unix time at millisecond precision.
 */
template <class Clock, class Duration>
std::chrono::sys_time<std::chrono::milliseconds> GetWallTime(
    std::chrono::time_point<Clock, Duration> time) {
    if constexpr (requires { Clock::to_sys(time); }) {
        return std::chrono::floor<std::chrono::milliseconds>(Clock::to_sys(time));
    } else {
        const auto utc = Clock::to_utc(time);
        using UtcClock = typename decltype(utc)::clock;
        return std::chrono::floor<std::chrono::milliseconds>(UtcClock::to_sys(utc));
    }
}

/**
 * @brief Obtain a regular file's metadata from the exact handle used for reads.
 * @param file Open local regular file.
 * @param name Basename of the request in the virtual filesystem.
 * @return Owning metadata snapshot or a native filesystem error.
 */
Result<FileInfo> GetLocalFileInfo(const XOS::Common::File& file, std::string_view name) {
    const auto info = file.GetInfo();
    if (!info) {
        return Result<FileInfo>::Failure(info.GetError());
    }
    const auto& value = info.GetValue();
    FileInfo    attributes{
        .name_     = std::string(name),
        .size_     = static_cast<std::uint64_t>(value.size_),
        .modified_ = {}};
    if (value.last_modified_) {
        attributes.modified_ = std::chrono::floor<std::chrono::milliseconds>(*value.last_modified_);
    }
    return Result<FileInfo>::Success(std::move(attributes));
}

/**
 * @brief Read native child entries from a mounted directory without following child links.
 * @param root Canonical native mount directory.
 * @param relative Validated relative directory name within the mount.
 * @return Child basenames and native metadata, or an I/O error.
 */
Result<std::vector<DirectoryEntry>> ListLocal(
    const std::filesystem::path& root,
    std::string_view             relative) {
    using Listing       = Result<std::vector<DirectoryEntry>>;
    const auto resolved = ResolveLocal(root, relative);
    if (!resolved) {
        return Listing::Failure(resolved.GetError());
    }
    auto listing = XOS::Common::FileEnumerator::Open(
        resolved.GetValue(),
        {.pattern_ = {},
         .types_   = XOS::Common::FileEntryType::FILE | XOS::Common::FileEntryType::DIRECTORY});
    if (!listing) {
        return Listing::Failure(listing.GetError());
    }

    // Native enumeration supplies metadata without opening every child separately.
    std::vector<DirectoryEntry> children;
    for (;;) {
        const auto next = listing.GetValue().Next();
        if (!next) {
            return Listing::Failure(next.GetError());
        }
        if (!next.GetValue()) {
            break;
        }
        const auto& entry    = *next.GetValue();
        auto        filename = entry.path_.filename();
        const auto  utf8     = filename.generic_u8string();
        const auto  name     = Detail::Utf8Bytes(utf8);
        if (Detail::IsRelativePath(name)) {
            children.push_back({
                std::move(filename),
                {.name_         = std::string(name),
                                  .size_         = entry.size_,
                                  .modified_     = entry.modified_,
                                  .is_directory_ = entry.type_ == XOS::Common::FileEntryType::DIRECTORY},
            });
        }
    }
    return Listing::Success(std::move(children));
}

}  // namespace

/**
 * @brief Access the singleton mount registry.
 * @return Process-wide registry.
 */
FileSystem& FileSystem::Instance() {
    static FileSystem instance;
    return instance;
}

/**
 * @brief Insert a validated mount at an unused path.
 * @param mountPath Validated UTF-8 mount point.
 * @param mount Backing state to retain.
 * @return Success or a duplicate mount error.
 */
Result<void> FileSystem::Insert(
    std::string_view                     mountPath,
    std::shared_ptr<const Detail::Mount> mount) {
    const std::unique_lock lock(RegistryMutex());
    if (!mounts_.try_emplace(std::string(mountPath), std::move(mount)).second) {
        return Result<void>::Failure(std::make_error_code(std::errc::file_exists));
    }
    return Result<void>::Success();
}

/**
 * @brief Open an archive and register it after validation succeeds.
 * @param mountPath Virtual mount point with an optional leading slash.
 * @param archivePath Native archive path.
 * @return Success or a path, archive or duplicate mount error.
 */
Result<void> FileSystem::MountArchive(
    const std::filesystem::path& mountPath,
    const std::filesystem::path& archivePath) {
    const auto utf8 = GetVirtualPath(mountPath);
    const auto key  = Detail::Utf8Bytes(utf8);
    if (!IsVirtualPath(key)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    auto archive = Archive::Open(archivePath);
    if (!archive) {
        return Result<void>::Failure(archive.GetError());
    }
    return Insert(
        key, std::make_shared<Detail::Mount>(Detail::Mount{std::move(archive).GetValue()}));
}

/**
 * @brief Canonicalize a native directory before registering it.
 * @param mountPath Virtual mount point with an optional leading slash.
 * @param directory Native directory to mount.
 * @return Success or a path, filesystem or duplicate mount error.
 */
Result<void> FileSystem::MountDirectory(
    const std::filesystem::path& mountPath,
    const std::filesystem::path& directory) {
    namespace fs    = std::filesystem;
    const auto utf8 = GetVirtualPath(mountPath);
    const auto key  = Detail::Utf8Bytes(utf8);
    if (!IsVirtualPath(key) || !XOS::Common::IsValidFilePath(directory)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    // Keep an absolute resolved root so later current-directory changes cannot affect lookups.
    std::error_code error;
    auto            root = fs::canonical(directory, error);
    if (error) {
        return Result<void>::Failure(error);
    }
    if (!fs::is_directory(root, error)) {
        return Result<void>::Failure(
            error ? error : std::make_error_code(std::errc::not_a_directory));
    }
    return Insert(key, std::make_shared<Detail::Mount>(Detail::Mount{std::move(root)}));
}

/**
 * @brief Remove a mount from future lookups.
 * @param mountPath Exact virtual mount point with an optional leading slash.
 * @return Success or a path error.
 */
Result<void> FileSystem::Unmount(const std::filesystem::path& mountPath) {
    const auto utf8 = GetVirtualPath(mountPath);
    const auto key  = Detail::Utf8Bytes(utf8);
    if (!IsVirtualPath(key)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    // Release any mapping after dropping the lock so unrelated readers may continue.
    decltype(mounts_)::node_type removed;
    {
        const std::unique_lock lock(RegistryMutex());
        const auto             it = mounts_.find(key);
        if (it == mounts_.end()) {
            return Result<void>::Failure(
                std::make_error_code(std::errc::no_such_file_or_directory));
        }
        removed = mounts_.extract(it);
    }
    return Result<void>::Success();
}

/**
 * @brief Locate the deepest owning mount by walking component boundaries.
 * @param mounts Mount table borrowed for the lookup.
 * @param path Validated absolute virtual path.
 * @param relative Set on success to the path within the selected mount.
 * @return Shared backing state or nullptr when the path has no mount.
 */
std::shared_ptr<const Detail::Mount> FileSystem::Find(
    const Detail::MountTable& mounts,
    std::string_view          path,
    std::string_view&         relative) {
    auto prefix = path;

    // A parent mount is considered only when no child mount owns the requested path.
    for (;;) {
        const auto it = mounts.find(prefix);
        if (it != mounts.end()) {
            const auto start = std::min(path.size(), prefix.size() + (prefix != "/"));
            relative         = path.substr(start);
            return it->second;
        }
        if (prefix == "/") {
            return {};
        }
        const auto slash = prefix.rfind('/');
        prefix           = prefix.substr(0, std::max<std::size_t>(1, slash));
    }
}

/**
 * @brief Look up attributes for a file or directory in the selected mount.
 * @param path Virtual path with an optional leading slash.
 * @return Owning metadata or a path, filesystem or archive error.
 */
Result<FileInfo> FileSystem::GetInfo(const std::filesystem::path& path) const {
    namespace fs    = std::filesystem;
    const auto utf8 = GetVirtualPath(path);
    const auto key  = Detail::Utf8Bytes(utf8);
    if (!IsVirtualPath(key)) {
        return Result<FileInfo>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::string_view                     relative;
    std::shared_ptr<const Detail::Mount> mount;
    {
        const std::shared_lock lock(RegistryMutex());
        if (IsVirtualDirectory(mounts_, key)) {
            return Result<FileInfo>::Success(VirtualDirectoryInfo(key));
        }
        mount = Find(mounts_, key, relative);
    }
    if (!mount) {
        return Result<FileInfo>::Failure(
            std::make_error_code(std::errc::no_such_file_or_directory));
    }

    // Assign the virtual basename for an archive mount root and for local directory aliases.
    const auto name = Detail::BaseName(key);
    if (const auto* archive = std::get_if<Archive>(&mount->source_)) {
        auto info = archive->GetInfoAt(relative);
        if (info && relative.empty()) {
            info.GetValue().name_ = name;
        }
        return info;
    }
    const auto resolved = ResolveLocal(std::get<fs::path>(mount->source_), relative);
    if (!resolved) {
        return Result<FileInfo>::Failure(resolved.GetError());
    }
    std::error_code error;
    const auto      status = fs::status(resolved.GetValue(), error);
    if (error) {
        return Result<FileInfo>::Failure(error);
    }
    if (fs::is_directory(status)) {
        FileInfo   info{.name_ = std::string(name), .modified_ = {}, .is_directory_ = true};
        const auto time = fs::last_write_time(resolved.GetValue(), error);
        if (!error) {
            info.modified_ = GetWallTime(time);
        }
        return Result<FileInfo>::Success(std::move(info));
    }
    const auto file = XOS::Common::File::Open(resolved.GetValue(), {.no_follow_ = true});
    if (!file) {
        return Result<FileInfo>::Failure(file.GetError());
    }
    return GetLocalFileInfo(file.GetValue(), name);
}

/**
 * @brief Open a stable read handle through the selected mount.
 * @param path Virtual file path with an optional leading slash.
 * @return Read handle or a path, filesystem or archive error.
 */
Result<File> FileSystem::OpenFile(const std::filesystem::path& path) const {
    namespace fs    = std::filesystem;
    const auto utf8 = GetVirtualPath(path);
    const auto key  = Detail::Utf8Bytes(utf8);
    if (!IsVirtualPath(key)) {
        return Result<File>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::string_view                     relative;
    std::shared_ptr<const Detail::Mount> mount;
    {
        const std::shared_lock lock(RegistryMutex());
        if (IsVirtualDirectory(mounts_, key)) {
            return Result<File>::Failure(std::make_error_code(std::errc::is_a_directory));
        }
        mount = Find(mounts_, key, relative);
    }
    if (!mount) {
        return Result<File>::Failure(std::make_error_code(std::errc::no_such_file_or_directory));
    }
    if (const auto* archive = std::get_if<Archive>(&mount->source_)) {
        return archive->OpenFileAt(relative);
    }

    // Resolve within the local mount before opening a native regular file.
    const auto resolved = ResolveLocal(std::get<fs::path>(mount->source_), relative);
    if (!resolved) {
        return Result<File>::Failure(resolved.GetError());
    }
    auto file = XOS::Common::File::Open(resolved.GetValue(), {.no_follow_ = true});
    if (!file) {
        return Result<File>::Failure(file.GetError());
    }
    auto info = GetLocalFileInfo(file.GetValue(), Detail::BaseName(key));
    if (!info) {
        return Result<File>::Failure(info.GetError());
    }
    return Result<File>::Success(File(std::move(file).GetValue(), std::move(info).GetValue()));
}

/**
 * @brief Resolve a file and read part of its contents.
 * @param path Virtual file path with an optional leading slash.
 * @param offset First logical byte.
 * @param output Destination buffer.
 * @return Bytes read or a lookup or I/O error.
 */
Result<std::size_t> FileSystem::ReadAt(
    const std::filesystem::path& path,
    std::uint64_t                offset,
    std::span<std::uint8_t>      output) const {
    const auto file = OpenFile(path);
    if (!file) {
        return Result<std::size_t>::Failure(file.GetError());
    }
    return file.GetValue().ReadAt(offset, output);
}

/**
 * @brief Resolve a file and read its entire contents within the caller's allocation bound.
 * @param path Virtual file path with an optional leading slash.
 * @param maxBytes Maximum logical size in bytes.
 * @return Owned contents or a lookup, I/O or size error.
 */
Result<std::vector<std::uint8_t>> FileSystem::ReadFile(
    const std::filesystem::path& path,
    std::size_t                  maxBytes) const {
    const auto file = OpenFile(path);
    if (!file) {
        return Result<std::vector<std::uint8_t>>::Failure(file.GetError());
    }
    return file.GetValue().ReadAll(maxBytes);
}

/**
 * @brief Capture the backing stores needed for a consistent mount traversal.
 * @return Copy of the mount table with shared ownership of the backing stores.
 */
Detail::MountTable FileSystem::Snapshot() const {
    const std::shared_lock lock(RegistryMutex());
    return mounts_;
}

/**
 * @brief Collect one virtual directory's visible children.
 * @param directory Virtual directory with an optional leading slash.
 * @return Owning child entries or a path, filesystem or archive error.
 */
Result<std::vector<DirectoryEntry>> FileSystem::List(const std::filesystem::path& directory) const {
    const auto utf8 = GetVirtualPath(directory);
    const auto path = Detail::Utf8Bytes(utf8);
    if (!IsVirtualPath(path)) {
        return Result<std::vector<DirectoryEntry>>::Failure(
            std::make_error_code(std::errc::invalid_argument));
    }
    return ListAt(Snapshot(), path);
}

/**
 * @brief Merge a backing directory with direct children of the virtual mount hierarchy.
 * @param mounts Snapshot retaining all backings and mount keys.
 * @param path Validated absolute virtual directory.
 * @return Child entries sorted by UTF-8 basename, or a directory lookup error.
 */
Result<std::vector<DirectoryEntry>> FileSystem::ListAt(
    const Detail::MountTable& mounts,
    std::string_view          path) {
    using Listing                                  = Result<std::vector<DirectoryEntry>>;
    const auto                              prefix = DirectoryPrefix(path);
    std::set<std::string_view, std::less<>> overlays;

    // Project deeper mount keys onto their first component below this directory.
    for (auto it = mounts.lower_bound(prefix); it != mounts.end() && it->first.starts_with(prefix);
         ++it) {
        const auto suffix = std::string_view(it->first).substr(prefix.size());
        if (!suffix.empty()) {
            overlays.emplace(suffix.substr(0, suffix.find('/')));
        }
    }
    const bool                  virtualDirectory = path == "/" || !overlays.empty();
    const auto                  directory        = Detail::PathFromUtf8(path);
    std::vector<DirectoryEntry> children;
    std::string_view            relative;

    // A missing backing directory can still be a mount ancestor. Other lookup errors propagate.
    if (const auto mount = Find(mounts, path, relative)) {
        const auto* archive = std::get_if<Archive>(&mount->source_);
        auto listing = archive
                           ? archive->ListAt(relative)
                           : ListLocal(std::get<std::filesystem::path>(mount->source_), relative);
        if (listing) {
            children = std::move(listing).GetValue();
            for (auto& entry : children) {
                entry.path_ = directory / entry.path_.filename();
            }
        } else if (
            !virtualDirectory || (listing.GetError() != std::errc::no_such_file_or_directory &&
                                  listing.GetError() != std::errc::not_a_directory)) {
            return Listing::Failure(listing.GetError());
        }
    } else if (!virtualDirectory) {
        return Listing::Failure(std::make_error_code(std::errc::no_such_file_or_directory));
    }

    // Mount hierarchy entries shadow any same-named backing children.
    std::erase_if(children, [&overlays](const DirectoryEntry& entry) {
        return overlays.contains(entry.info_.name_);
    });
    for (const auto name : overlays) {
        children.push_back({directory / Detail::PathFromUtf8(name), VirtualDirectoryInfo(name)});
    }
    std::sort(
        children.begin(),
        children.end(),
        [](const DirectoryEntry& left, const DirectoryEntry& right) {
            return left.info_.name_ < right.info_.name_;
        });
    return Listing::Success(std::move(children));
}

/**
 * @brief Visit a subtree against one mount snapshot without locking across callbacks.
 * @param directory Virtual starting directory with an optional leading slash.
 * @param visitor Callback returning false to stop.
 * @return Success or a path, filesystem or archive error.
 * @throws Any exception raised by the callback.
 */
Result<void> FileSystem::Walk(const std::filesystem::path& directory, const EntryVisitor& visitor)
    const {
    const auto utf8 = GetVirtualPath(directory);
    const auto path = Detail::Utf8Bytes(utf8);
    if (!visitor || !IsVirtualPath(path)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto mounts  = Snapshot();
    auto       listing = ListAt(mounts, path);
    if (!listing) {
        return Result<void>::Failure(listing.GetError());
    }

    // Reverse siblings on the stack so the lexically first child is visited first.
    auto pending = std::move(listing).GetValue();
    std::reverse(pending.begin(), pending.end());
    while (!pending.empty()) {
        auto entry = std::move(pending.back());
        pending.pop_back();
        if (!visitor(entry)) {
            break;
        }
        if (entry.info_.is_directory_) {
            const auto childPath = entry.path_.generic_u8string();
            auto       children  = ListAt(mounts, Detail::Utf8Bytes(childPath));
            if (!children) {
                return Result<void>::Failure(children.GetError());
            }
            auto& entries = children.GetValue();
            pending.insert(
                pending.end(),
                std::make_move_iterator(entries.rbegin()),
                std::make_move_iterator(entries.rend()));
        }
    }
    return Result<void>::Success();
}

}  // namespace XOS::Rof
