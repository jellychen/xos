/**
 * @file archive.cc
 * @brief Dispatches archive operations through a thread-safe format registry.
 */

#include "archive.h"
#include "archive-backend.h"
#include "../util.h"
#include "../../path/detail.h"

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <set>

namespace XOS::Common::Shutil {
namespace {

using namespace Detail;

/**
 * @brief Immutable format and callback shared across in-flight calls.
 */
template <class Callback>
using Entry = std::pair<ArchiveFormat, Callback>;

/**
 * @brief Stores custom formats and explicit removals of built-in formats.
 */
struct Registry {
    /**
     * @brief Guards registration and lookup. User callbacks run after releasing this mutex.
     */
    std::mutex mutex_;

    /**
     * @brief Registered archive writers indexed by format name and retained across dispatch.
     */
    std::map<std::string, std::shared_ptr<const Entry<ArchiveWriter>>, std::less<>> writers_;

    /**
     * @brief Registered archive readers indexed by format name and retained across callback
     * dispatch.
     */
    std::map<std::string, std::shared_ptr<const Entry<ArchiveReader>>, std::less<>> readers_;

    /**
     * @brief Built-in formats explicitly removed from the writer registry.
     */
    std::set<std::string, std::less<>> removed_writers_;

    /**
     * @brief Built-in formats explicitly removed from the reader registry.
     */
    std::set<std::string, std::less<>> removed_readers_;
};

/**
 * @brief Obtain the process-wide format registry.
 * @return Registry reference.
 */
Registry& Formats() {
    static Registry registry;
    return registry;
}

/**
 * @brief Find one immutable built-in archive descriptor.
 * @param name Requested public format name.
 * @return Matching descriptor or null.
 */
const BuiltinArchive* Builtin(std::string_view name) {
    for (const auto& format : BuiltinArchives()) {
        if (format.name_ == name) {
            return &format;
        }
    }
    return nullptr;
}

/**
 * @brief Build the public list entry for a built-in format.
 * @param format Built-in descriptor.
 * @return Description including all readable suffixes for that format.
 */
ArchiveFormat Describe(const BuiltinArchive& format) {
    ArchiveFormat description{
        std::string(format.name_),
        {std::string(format.extension_)},
        format.name_ == "zip" ? "ZIP archive" : "TAR archive"};
    if (!format.alias_.empty()) {
        description.extensions_.emplace_back(format.alias_);
    }
    return description;
}

/**
 * @brief Report available built-ins plus custom entries in name order.
 * @tparam Callback Reader or writer signature.
 * @param custom Borrows registry entries under lock.
 * @param removed Borrows removed formats under lock.
 * @param includeBuiltins Whether system archive support is available.
 * @return Owned metadata snapshot.
 */
template <class Callback>
std::vector<ArchiveFormat> List(
    const std::map<std::string, std::shared_ptr<const Entry<Callback>>, std::less<>>& custom,
    const std::set<std::string, std::less<>>&                                         removed,
    bool includeBuiltins) {
    std::vector<ArchiveFormat> result;
    if (includeBuiltins) {
        for (const auto& format : BuiltinArchives()) {
            if (!removed.contains(format.name_) && !custom.contains(format.name_)) {
                result.push_back(Describe(format));
            }
        }
    }
    for (const auto& [name, entry] : custom) {
        static_cast<void>(name);
        result.push_back(entry->first);
    }
    std::sort(result.begin(), result.end(), [](const ArchiveFormat& a, const ArchiveFormat& b) {
        return a.name_ < b.name_;
    });
    return result;
}

/**
 * @brief Find the name whose registered extension is the longest filename suffix.
 * @param filename Archive name in filesystem spelling.
 * @param registry Available formats protected by the caller's registry lock.
 * @return Format name borrowed until the registry lock is released, or an empty view.
 */
std::string_view Detect(std::string_view filename, const Registry& registry) {
    std::string_view name;
    std::size_t      length   = 0;
    const auto       consider = [&](std::string_view format, std::string_view suffix) {
        if ((suffix.size() > length || (suffix.size() == length && format < name)) &&
            filename.ends_with(suffix)) {
            name   = format;
            length = suffix.size();
        }
    };
    for (const auto& [format, reader] : registry.readers_) {
        for (const auto& suffix : reader->first.extensions_) {
            consider(format, suffix);
        }
    }
    // Recognize built-ins even on hosts without an archiver so the caller gets unsupported.
    for (const auto& format : BuiltinArchives()) {
        if (!registry.removed_readers_.contains(format.name_) &&
            !registry.readers_.contains(format.name_)) {
            consider(format.name_, format.extension_);
            if (!format.alias_.empty()) {
                consider(format.name_, format.alias_);
            }
        }
    }
    return name;
}

/**
 * @brief Verify a format name and filename suffixes before registering a callback.
 * @param format Borrowed format registration.
 * @return True for nonempty names and properly delimited extensions.
 */
bool Valid(const ArchiveFormat& format) {
    if (format.name_.empty() || Path::Detail::HasNul(format.name_)) {
        return false;
    }
    return std::all_of(
        format.extensions_.begin(), format.extensions_.end(), [](const std::string& value) {
            return value.size() > 1 && value.front() == '.' && !Path::Detail::HasNul(value) &&
                   value.find_first_of("/\\") == value.npos;
        });
}

}  // namespace

/**
 * @brief Find an archive writer and invoke it without changing the process directory.
 * @param baseName Output base name.
 * @param format Requested format.
 * @param rootDir Root path.
 * @param baseDir Archive member path relative to the root.
 * @return Archive destination or a filesystem or registry error.
 */
FileResult MakeArchive(
    Path::PathView   baseName,
    std::string_view format,
    Path::PathView   rootDir,
    Path::PathView   baseDir) {
    try {
        NativePath  first, second, third;
        const auto& name = Path::Detail::BorrowNative(baseName, first);
        const auto& root = Path::Detail::BorrowNative(rootDir, second);
        const auto& base = Path::Detail::BorrowNative(baseDir, third);
        if (!IsValidFilePath(name) || !IsValidFilePath(root) || !IsValidFilePath(base)) {
            return FileResult::Failure(Error(std::errc::invalid_argument));
        }
        std::shared_ptr<const Entry<ArchiveWriter>> callback;
        {
            const std::lock_guard lock(Formats().mutex_);
            const auto            entry = Formats().writers_.find(format);
            if (entry != Formats().writers_.end()) {
                callback = entry->second;
            } else if (Formats().removed_writers_.contains(format)) {
                return FileResult::Failure(Error(std::errc::invalid_argument));
            }
        }
        if (callback) {
            return callback->second(name, root, base);
        }
        const auto* builtin = Builtin(format);
        return builtin ? WriteBuiltinArchive(*builtin, name, root, base)
                       : FileResult::Failure(Error(std::errc::invalid_argument));
    } catch (const std::filesystem::filesystem_error& error) {
        return FileResult::Failure(error.code());
    }
}

/**
 * @brief Extract through an explicit format or the best matching registered suffix.
 * @param filename Archive to read.
 * @param extractDir Output directory.
 * @param format Explicit format, or an empty name to infer from the archive suffix.
 * @return Empty code on success or an extraction error.
 */
std::error_code
UnpackArchive(Path::PathView filename, Path::PathView extractDir, std::string_view format) {
    try {
        NativePath  first, second;
        const auto& name = Path::Detail::BorrowNative(filename, first);
        const auto& root = Path::Detail::BorrowNative(extractDir, second);
        if (!IsValidFilePath(name) || !IsValidFilePath(root)) {
            return Error(std::errc::invalid_argument);
        }
        const auto spelling = format.empty() ? Path::Detail::EncodeNative(name) : std::string{};
        std::shared_ptr<const Entry<ArchiveReader>> callback;
        bool                                        builtin = false;
        {
            auto&                 registry = Formats();
            const std::lock_guard lock(registry.mutex_);
            const auto            selected = format.empty() ? Detect(spelling, registry) : format;
            const auto            entry    = registry.readers_.find(selected);
            if (entry != registry.readers_.end()) {
                callback = entry->second;
            } else {
                builtin = Builtin(selected) && !registry.removed_readers_.contains(selected);
            }
        }
        if (callback) {
            return callback->second(name, root);
        }
        return builtin ? ReadBuiltinArchive(name, root) : Error(std::errc::invalid_argument);
    } catch (const std::filesystem::filesystem_error& error) {
        return error.code();
    }
}

/**
 * @brief Report archive writers available to the current process.
 * @return Sorted format descriptions.
 */
std::vector<ArchiveFormat> GetArchiveFormats() {
    const bool            builtin = !ArchiveTool().empty();
    const std::lock_guard lock(Formats().mutex_);
    return List(Formats().writers_, Formats().removed_writers_, builtin);
}

/**
 * @brief Report archive readers available to the current process.
 * @return Sorted format descriptions.
 */
std::vector<ArchiveFormat> GetUnpackFormats() {
    const bool            builtin = !ArchiveTool().empty();
    const std::lock_guard lock(Formats().mutex_);
    return List(Formats().readers_, Formats().removed_readers_, builtin);
}

/**
 * @brief Register a custom archive writer.
 * @param format Metadata for the writer.
 * @param writer Owned callback.
 * @return Empty code or a registration error.
 */
std::error_code RegisterArchiveFormat(const ArchiveFormat& format, ArchiveWriter writer) {
    if (!Valid(format) || !writer) {
        return Error(std::errc::invalid_argument);
    }
    auto entry = std::make_shared<const Entry<ArchiveWriter>>(format, std::move(writer));
    std::shared_ptr<const Entry<ArchiveWriter>> old;
    {
        const std::lock_guard lock(Formats().mutex_);
        auto&                 slot = Formats().writers_[format.name_];
        old                        = std::exchange(slot, std::move(entry));
    }
    return {};
}

/**
 * @brief Remove a registered writer or disable a built-in writer of the same name.
 * @param name Format name.
 * @return True when a writer was present.
 */
bool UnregisterArchiveFormat(std::string_view name) {
    decltype(Registry::writers_)::node_type removed;
    bool                                    builtin = false;
    {
        const std::lock_guard lock(Formats().mutex_);
        // Mark a built-in as removed before detaching its replacement. A failed allocation
        // then leaves both the built-in visibility and the registered callback unchanged.
        builtin          = Builtin(name) && Formats().removed_writers_.emplace(name).second;
        const auto entry = Formats().writers_.find(name);
        if (entry != Formats().writers_.end()) {
            removed = Formats().writers_.extract(entry);
        }
    }
    return !removed.empty() || builtin;
}

/**
 * @brief Register a custom archive reader with non-conflicting suffixes.
 * @param format Metadata for the reader.
 * @param reader Owned callback.
 * @return Empty code or an error for overlapping suffixes.
 */
std::error_code RegisterUnpackFormat(const ArchiveFormat& format, ArchiveReader reader) {
    if (!Valid(format) || format.extensions_.empty() || !reader) {
        return Error(std::errc::invalid_argument);
    }
    auto entry = std::make_shared<const Entry<ArchiveReader>>(format, std::move(reader));
    std::shared_ptr<const Entry<ArchiveReader>> old;
    {
        auto&                 registry = Formats();
        const std::lock_guard lock(registry.mutex_);
        const auto            usesSuffix = [&format](std::string_view suffix) {
            const auto& extensions = format.extensions_;
            return std::find(extensions.begin(), extensions.end(), suffix) != extensions.end();
        };
        // Compare borrowed descriptors under the lock. Only listings need copies and sorting.
        for (const auto& [name, other] : registry.readers_) {
            const auto& extensions = other->first.extensions_;
            if (name != format.name_ &&
                std::any_of(extensions.begin(), extensions.end(), usesSuffix)) {
                return Error(std::errc::file_exists);
            }
        }
        for (const auto& other : BuiltinArchives()) {
            if (other.name_ != format.name_ && !registry.removed_readers_.contains(other.name_) &&
                !registry.readers_.contains(other.name_) &&
                (usesSuffix(other.extension_) || usesSuffix(other.alias_))) {
                return Error(std::errc::file_exists);
            }
        }
        auto& slot = registry.readers_[format.name_];
        old        = std::exchange(slot, std::move(entry));
    }
    return {};
}

/**
 * @brief Remove a registered reader or disable a built-in reader.
 * @param name Format name.
 * @return True when a reader was present.
 */
bool UnregisterUnpackFormat(std::string_view name) {
    decltype(Registry::readers_)::node_type removed;
    bool                                    builtin = false;
    {
        const std::lock_guard lock(Formats().mutex_);
        // Resolve the only allocating operation before detaching a custom reader.
        builtin          = Builtin(name) && Formats().removed_readers_.emplace(name).second;
        const auto entry = Formats().readers_.find(name);
        if (entry != Formats().readers_.end()) {
            removed = Formats().readers_.extract(entry);
        }
    }
    return !removed.empty() || builtin;
}

}  // namespace XOS::Common::Shutil
