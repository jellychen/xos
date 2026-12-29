/**
 * @file assets.cc
 * @brief Resolve mounted UI resource addresses independently of native drive letters.
 */

#include "assets.h"

#include "../../../common/files/util.h"
#include "../../../common/strings/utf8.h"

#if defined(XOS_UI_HAS_ROF)
#include "../../rof/archive.h"
#endif

#include <algorithm>
#include <map>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <utility>

namespace XOS::UI::Assets {
namespace {

namespace FS = std::filesystem;

/**
 * @brief Prefix consumed before evaluating the mount name or any path segments.
 */
constexpr std::string_view kScheme = "assets://";

/**
 * @brief A retained mount snapshot. An open archive takes precedence over the directory.
 */
struct Source {
    /**
     * @brief Canonical local root, empty for archive mounts.
     */
    FS::path directory_;
#if defined(XOS_UI_HAS_ROF)
    /**
     * @brief Shared archive handle kept alive during reads that race with unmount.
     */
    std::optional<Rof::Archive> archive_;
#endif
};

/**
 * @brief Process-wide table shared by directory and archive registrations.
 */
class Registry {
public:

    /**
     * @brief Readers copy their source under a shared lock. Only registration and removal write.
     */
    std::shared_mutex mutex_;

    /**
     * @brief Case-sensitive mount names, including the empty key for the default source.
     */
    std::map<std::string, Source, std::less<>> mounts_;
};

/**
 * @brief Share one lazily constructed registry across UI resource consumers.
 * @return A process-lifetime registry whose mutex protects the mount table.
 */
[[nodiscard]] Registry& Mounts() {
    /*
     * Function-local construction also covers first use from concurrent loaders.
     */
    static Registry registry;
    return registry;
}

/**
 * @brief Reject ambiguous path components and delimiters in a mount name.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @return True for the default name or a valid UTF-8 mount identifier.
 */
[[nodiscard]] bool ValidName(std::string_view name) {
    return name != "." && name != ".." && Common::IsValidUtf8(name) &&
           name.find_first_of(std::string_view("/\\:\0", 4)) == std::string_view::npos;
}

/**
 * @brief Publish a fully opened source without replacing an existing mount.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @param source Open source transferred to the registry on success.
 * @return Success, or file_exists when the name is already in use.
 */
[[nodiscard]] Result<void> Register(std::string_view name, Source&& source) {
    /*
     * Serialize publication with unmount and reject collisions atomically.
     */
    auto&            registry = Mounts();
    std::unique_lock lock(registry.mutex_);
    if (!registry.mounts_.try_emplace(std::string(name), std::move(source)).second) {
        return Result<void>::Failure(std::make_error_code(std::errc::file_exists));
    }
    return Result<void>::Success();
}

/**
 * @brief Parse a mounted path and retain its source for use after unlocking.
 * @param path Asset URL including the scheme.
 * @param relative Initially empty output path, valid only on success.
 * @return A source snapshot, or an invalid path or missing mount error.
 */
[[nodiscard]] Result<Source> Lookup(const FS::path& path, FS::path& relative) {
    /*
     * Parse a private UTF-8 copy so Windows separators can be normalized in place.
     */
    const auto invalid = std::make_error_code(std::errc::invalid_argument);
    auto       text    = ToUtf8(path);
#if defined(_WIN32)
    std::replace(text.begin(), text.end(), '\\', '/');
#endif

    /*
     * Only the explicit :/ delimiter selects a named mount. A plain first segment belongs to the
     * path.
     */
    auto             tail = std::string_view(text).substr(kScheme.size());
    std::string_view name;
    const auto       separator = tail.find(":/");
    if (separator != tail.npos) {
        name = tail.substr(0, separator);
        if (name.empty() || !ValidName(name)) {
            return Result<Source>::Failure(invalid);
        }
        tail.remove_prefix(separator + 2);
    }
    if (tail.starts_with('/') || tail.find_first_of(std::string_view("\\:\0", 3)) != tail.npos ||
        !Common::IsValidUtf8(tail)) {
        return Result<Source>::Failure(invalid);
    }

    /*
     * Reduce dot segments after separating the mount. Never allow a parent above its root.
     */
    while (!tail.empty()) {
        /*
         * Consume one UTF-8 segment at a time. The last segment has no following slash.
         */
        const auto end  = tail.find('/');
        const auto part = tail.substr(0, end);
        if (part == "..") {
            if (relative.empty()) {
                return Result<Source>::Failure(invalid);
            }
            relative = relative.parent_path();
        } else if (part != "." && !part.empty()) {
            relative /= FromUtf8(part);
        }
        if (end == tail.npos) {
            break;
        }
        tail.remove_prefix(end + 1);
    }

    /*
     * Only the table lookup and handle copy require synchronization.
     */
    auto&            registry = Mounts();
    std::shared_lock lock(registry.mutex_);
    const auto       found = registry.mounts_.find(name);
    if (found == registry.mounts_.end()) {
        return Result<Source>::Failure(std::make_error_code(std::errc::no_such_file_or_directory));
    }
    return Result<Source>::Success(found->second);
}

/**
 * @brief Resolve links and junctions before comparing complete path components.
 * @param root Canonical native directory recorded at mount time.
 * @param relative Normalized path relative to the mount root.
 * @return The canonical path, a filesystem error or permission_denied outside the root.
 */
[[nodiscard]] Result<FS::path> LocalPath(const FS::path& root, const FS::path& relative) {
    /*
     * Use error-code overloads for filesystem failures, including concurrent removal.
     */
    std::error_code error;

    /*
     * Compare the resolved target against the canonical mount root, including directory boundaries.
     */
    auto path = FS::canonical(relative.empty() ? root : root / relative, error);
    if (error) {
        return Result<FS::path>::Failure(error);
    }
    if (std::ranges::mismatch(root, path).in1 != root.end()) {
        return Result<FS::path>::Failure(std::make_error_code(std::errc::permission_denied));
    }
    return Result<FS::path>::Success(std::move(path));
}

}  // namespace

/**
 * @brief Register a directory after resolving its absolute, canonical path.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @param directory Existing local directory to expose as the mount root.
 * @return Success, or an invalid path, filesystem or duplicate mount error.
 */
Result<void> MountDirectory(std::string_view name, const FS::path& directory) {
    if (!ValidName(name) || directory.empty()) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    /*
     * Use error-code overloads for filesystem failures, including concurrent removal.
     */
    std::error_code error;

    /*
     * Finish all filesystem work before taking the registry lock.
     */
    Source source;
    source.directory_ = FS::canonical(directory, error);
    if (error) {
        return Result<void>::Failure(error);
    }
    if (!FS::is_directory(source.directory_, error)) {
        return Result<void>::Failure(
            error ? error : std::make_error_code(std::errc::not_a_directory));
    }
    return Register(name, std::move(source));
}

/**
 * @brief Open a ROF package once and retain its handle until the last reader finishes.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @param archive Native path to the ROF package.
 * @return Success, a mount or archive error, or operation_not_supported without ROF.
 */
Result<void> MountArchive(std::string_view name, const FS::path& archive) {
    if (!ValidName(name) || archive.empty()) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#if defined(XOS_UI_HAS_ROF)

    /*
     * Archive validation may perform I/O and must run outside the registry lock.
     */
    auto opened = Rof::Archive::Open(archive);
    if (!opened) {
        return Result<void>::Failure(opened.GetError());
    }

    /*
     * Move the open handle into the published snapshot only after validation succeeds.
     */
    Source source;
    source.archive_ = std::move(opened).GetValue();
    return Register(name, std::move(source));
#else
    return Result<void>::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Remove a mount from future lookups. Active reads retain their own source.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @return Success, or no_such_file_or_directory if the name was absent.
 */
Result<void> Unmount(std::string_view name) {
    /*
     * Serialize removal with registration and source lookup.
     */
    auto&            registry = Mounts();
    std::unique_lock lock(registry.mutex_);

    /*
     * Detach the node under lock but destroy its potentially last archive handle after unlocking.
     */
    auto retired = registry.mounts_.extract(std::string(name));
    lock.unlock();
    if (retired.empty()) {
        return Result<void>::Failure(std::make_error_code(std::errc::no_such_file_or_directory));
    }
    return Result<void>::Success();
}

/**
 * @brief Inspect native path characters without collapsing the scheme separators.
 * @param path Native path or assets:// resource URL.
 * @return True if the path starts with assets://.
 */
bool IsAsset(const FS::path& path) {
    /*
     * Use the native character width without allocating a new prefix on each lookup.
     */
    static const FS::path prefix(kScheme);
    return path.native().starts_with(prefix.native());
}

/**
 * @brief Convert a UTF-8 resource identifier to the platform path representation.
 * @param value UTF-8 path or resource URL borrowed for this call.
 * @return An owned path with the original separators.
 */
FS::path FromUtf8(std::string_view value) {
    return FS::path(
        std::u8string_view(reinterpret_cast<const char8_t*>(value.data()), value.size()));
}

/**
 * @brief Encode a path for UI attributes without normalizing its separators.
 * @param path Native path or assets:// resource URL.
 * @return The path as an owned UTF-8 string.
 */
std::string ToUtf8(const FS::path& path) {
    /*
     * Keep the C++20 UTF-8 buffer alive through the character conversion.
     */
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

/**
 * @brief Find the base directory for references inside a document.
 * @param path Native path or assets:// resource URL.
 * @return The native parent or the asset URL through its final separator.
 */
FS::path Parent(const FS::path& path) {
    if (!IsAsset(path)) {
        return path.parent_path();
    }

    /*
     * Preserve both slashes when the document lives directly under the mount root.
     */
    auto       text = ToUtf8(path);
    const auto last = text.find_last_of("/\\");
    return FromUtf8(std::string_view(text).substr(0, last + 1));
}

/**
 * @brief Join a relative reference to its document directory before opening it.
 * @param directory Base path of the document, or empty for an unresolved relative reference.
 * @param reference Native path or asset reference from the document.
 * @return The joined path, or the original absolute path or explicit asset URL.
 */
FS::path Resolve(const FS::path& directory, const FS::path& reference) {
    if (directory.empty() || IsAsset(reference) || reference.is_absolute()) {
        return reference;
    }
    if (!IsAsset(directory)) {
        return directory / reference;
    }

    /*
     * Native path joining can collapse the two slashes that identify the scheme.
     */
    auto base = ToUtf8(directory);
    if (!base.ends_with('/')) {
        base += '/';
    }
    return FromUtf8(base + ToUtf8(reference));
}

/**
 * @brief Query a native or mounted directory without reading file contents.
 * @param path Native path or assets:// resource URL.
 * @return True only when lookup succeeds and the entry is a directory.
 */
bool IsDirectory(const FS::path& path) {
    /*
     * Use error-code overloads for filesystem failures, including concurrent removal.
     */
    std::error_code error;
    if (!IsAsset(path)) {
        return FS::is_directory(path, error);
    }

    /*
     * Keep the source snapshot alive until the last operation on its relative path.
     */
    FS::path   relative;
    const auto source = Lookup(path, relative);
    if (!source) {
        return false;
    }
#if defined(XOS_UI_HAS_ROF)
    if (const auto& archive = source.GetValue().archive_) {
        /*
         * Query the archive index without inflating the contents.
         */
        const auto info = archive->GetInfo(relative);
        return info && info.GetValue().is_directory_;
    }
#endif

    /*
     * Directory mounts must reject links that resolve outside their root.
     */
    const auto local = LocalPath(source.GetValue().directory_, relative);
    return local && FS::is_directory(local.GetValue(), error);
}

/**
 * @brief Read a native file or a mounted resource into an owned byte buffer.
 * @param path Native path or assets:// resource URL.
 * @param maxBytes Maximum uncompressed byte count, inclusive.
 * @return Owned bytes, or a resolution, I/O, decompression or size limit error.
 */
Result<std::vector<std::uint8_t>> ReadFile(const FS::path& path, std::size_t maxBytes) {
    using Bytes = Result<std::vector<std::uint8_t>>;
    if (!IsAsset(path)) {
        return Common::ReadFile(path, maxBytes);
    }

    /*
     * Keep the source snapshot alive until the last operation on its relative path.
     */
    FS::path   relative;
    const auto source = Lookup(path, relative);
    if (!source) {
        return Bytes::Failure(source.GetError());
    }
    if (relative.empty()) {
        return Bytes::Failure(std::make_error_code(std::errc::is_a_directory));
    }
#if defined(XOS_UI_HAS_ROF)
    if (const auto& archive = source.GetValue().archive_) {
        /*
         * Apply the size limit to the decoded stream, including compressed entries.
         */
        auto file = archive->OpenFile(relative);
        if (!file) {
            return Bytes::Failure(file.GetError());
        }
        return file.GetValue().ReadAll(maxBytes);
    }
#endif

    /*
     * Directory mounts must reject links that resolve outside their root.
     */
    const auto local = LocalPath(source.GetValue().directory_, relative);
    if (!local) {
        return Bytes::Failure(local.GetError());
    }
    return Common::ReadFile(local.GetValue(), maxBytes);
}

/**
 * @brief Read text verbatim, preserving embedded NUL bytes and line endings.
 * @param path Native path or assets:// resource URL.
 * @param maxBytes Maximum uncompressed byte count, inclusive.
 * @return An owned byte string, or the underlying file read error.
 */
Result<std::string> ReadText(const FS::path& path, std::size_t maxBytes) {
    /*
     * Use the binary reader so native files and packages obey the same byte limit.
     */
    const auto bytes = ReadFile(path, maxBytes);
    if (!bytes) {
        return Result<std::string>::Failure(bytes.GetError());
    }

    /*
     * Use the full byte range so embedded zeroes survive the conversion.
     */
    const auto& data = bytes.GetValue();
    return Result<std::string>::Success(std::string(data.begin(), data.end()));
}

}  // namespace XOS::UI::Assets
