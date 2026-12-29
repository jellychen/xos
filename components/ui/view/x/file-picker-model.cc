/**
 * @file file-picker-model.cc
 * @brief Reads native directory metadata without modifying the filesystem.
 */

#include "file-picker-model.h"

#include <algorithm>
#include <array>
#include <cstdlib>

#if defined(_WIN32)
#include <windows.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>
#elif defined(NXR_UI_LINUX_GLIB)
#include <glib.h>
#endif

namespace XOS::UI::Detail {
namespace {

#if defined(_WIN32)
/**
 * @brief Resolve the shell's redirected path without probing the destination.
 * @param id Stable identifier for the target.
 * @return Native path for the selected system directory.
 */
std::filesystem::path KnownDirectory(REFKNOWNFOLDERID id) {
    PWSTR      value  = nullptr;
    const auto status = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &value);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(value, CoTaskMemFree);
    return SUCCEEDED(status) && path ? std::filesystem::path(path.get()) : std::filesystem::path{};
}
#endif

/**
 * @brief Fold ASCII for extension comparisons and preserve UTF-8 text bytes.
 * @param text Text supplied by the caller.
 * @return Normalized string for case-insensitive comparison.
 */
std::string Fold(std::string_view text) {
    std::string key(text);
    for (auto& value : key) {
        if (value >= 'A' && value <= 'Z') {
            value += 'a' - 'A';
        }
    }
    return key;
}

/**
 * @brief Compile suffixes once when projecting a directory.
 * @param suffixes Accepted file name suffixes.
 * @param allowWildcard Whether a wildcard accepts every file type.
 * @return The matching value, or no value if unavailable.
 */
std::optional<std::vector<std::string>> CompileSuffixes(
    std::span<const std::string> suffixes,
    bool                         allowWildcard) {
    if (suffixes.empty()) {
        return std::nullopt;
    }
    std::vector<std::string> result;
    result.reserve(suffixes.size());
    for (auto extension : suffixes) {
        if (allowWildcard && (extension.empty() || extension == "*")) {
            return std::nullopt;
        }
        if (extension.starts_with("*.")) {
            extension.erase(0, 1);
        }
        if (extension.empty() || extension == "." ||
            extension.find_first_of("*?/\\") != std::string::npos) {
            continue;
        }
        if (!extension.starts_with('.')) {
            extension.insert(0, 1, '.');
        }
        result.push_back(Fold(extension));
    }
    return result;
}

/**
 * @brief Test a folded filename against a compiled suffix set.
 * @param key Lookup key.
 * @param suffixes Accepted file name suffixes.
 * @return True if the operation succeeds.
 */
bool MatchesSuffix(std::string_view key, const std::optional<std::vector<std::string>>& suffixes) {
    return !suffixes || std::ranges::any_of(
                            *suffixes, [&](const auto& suffix) { return key.ends_with(suffix); });
}

}

/**
 * @brief Copy a native path as UTF-8.
 * @param path File path or resource identifier.
 * @return Display text for the native file path.
 */
std::string PickerPathText(const std::filesystem::path& path) {
    try {
        const auto text = path.u8string();
        return {text.begin(), text.end()};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

/**
 * @brief Construct a native path from UTF-8.
 * @param text Text supplied by the caller.
 * @return Native path for the supplied text.
 */
std::filesystem::path PickerPath(std::string_view text) {
    try {
        return std::filesystem::path(std::u8string(text.begin(), text.end()));
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

/**
 * @brief Returns the display format of an image supported by file previews.
 * @param path File path or resource identifier.
 * @return A borrowed view of the picker image kind.
 */
std::string_view PickerImageKind(const std::filesystem::path& path) {
    const auto extension = Fold(PickerPathText(path.extension()));
    if (extension == ".jpg" || extension == ".jpeg") {
        return "JPEG";
    }
    if (extension == ".png") {
        return "PNG";
    }
    if (extension == ".webp") {
        return "WebP";
    }
    if (extension == ".gif") {
        return "GIF";
    }
    if (extension == ".bmp") {
        return "BMP";
    }
    return {};
}

/**
 * @brief Validate a leaf before creating a folder or returning a save destination.
 * @param leaf Leaf.
 * @return True for a valid file name without directory components.
 */
bool IsPickerLeaf(const std::filesystem::path& leaf) {
    if (leaf.empty() || leaf != leaf.filename() || leaf == "." || leaf == "..") {
        return false;
    }
#if defined(_WIN32)
    const auto& name = leaf.native();
    if (name.ends_with(L'.') || name.ends_with(L' ') ||
        name.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos ||
        std::ranges::any_of(name, [](wchar_t value) { return value < L' '; })) {
        return false;
    }
    auto device = name.substr(0, name.find(L'.'));
    while (!device.empty() && device.back() == L' ') {
        device.pop_back();
    }
    for (auto& value : device) {
        if (value >= L'a' && value <= L'z') {
            value -= L'a' - L'A';
        }
    }
    if (device == L"CON" || device == L"PRN" || device == L"AUX" || device == L"NUL" ||
        device == L"CONIN$" || device == L"CONOUT$") {
        return false;
    }
    if (device.size() == 4 && (device.starts_with(L"COM") || device.starts_with(L"LPT")) &&
        std::wstring_view(L"123456789\u00b9\u00b2\u00b3").find(device.back()) !=
            std::wstring_view::npos) {
        return false;
    }
#endif
    return true;
}

/**
 * @brief Match normalized suffixes, including multi-part extensions.
 * @param path File path or resource identifier.
 * @param suffixes Accepted file name suffixes.
 * @param allowWildcard Whether a wildcard accepts every file type.
 * @return True if the operation succeeds.
 */
bool MatchesPickerExtensions(
    const std::filesystem::path& path,
    std::span<const std::string> suffixes,
    bool                         allowWildcard) {
    if (suffixes.empty()) {
        return true;
    }
    return MatchesSuffix(
        Fold(PickerPathText(path.filename())), CompileSuffixes(suffixes, allowWildcard));
}

/**
 * @brief Use the native Windows profile or the POSIX home environment variable.
 * @return Initial home directory for the file chooser.
 */
std::filesystem::path PickerHome() {
#if defined(_WIN32)
    if (auto home = KnownDirectory(FOLDERID_Profile); !home.empty()) {
        return home;
    }
    if (const auto* home = _wgetenv(L"USERPROFILE")) {
        return std::filesystem::path(home);
    }
#elif defined(NXR_UI_LINUX_GLIB)
    if (const auto* home = g_get_home_dir()) {
        return std::filesystem::path(home);
    }
#else
    if (const auto* home = std::getenv("HOME")) {
        return std::filesystem::path(home);
    }
#endif
    return {};
}

/**
 * @brief Use Windows Known Folders and Linux user-dir settings, with home-relative fallbacks.
 * @return Named places available for navigation.
 */
std::vector<std::pair<std::string_view, std::filesystem::path>> PickerUserDirectories() {
    const auto           home = PickerHome();
    constexpr std::array names{"Desktop", "Documents", "Downloads"};
    std::vector<std::pair<std::string_view, std::filesystem::path>> directories;
    if (!home.empty()) {
        directories.emplace_back("Home", home);
    }
    for (std::size_t index = 0; index < names.size(); ++index) {
        std::filesystem::path path;
#if defined(_WIN32)
        constexpr std::array folders{&FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads};
        path = KnownDirectory(*folders[index]);
#elif defined(NXR_UI_LINUX_GLIB)
        constexpr std::array folders{
            G_USER_DIRECTORY_DESKTOP, G_USER_DIRECTORY_DOCUMENTS, G_USER_DIRECTORY_DOWNLOAD};
        if (const auto* location = g_get_user_special_dir(folders[index])) {
            path = location;
        }
#endif
        if (path.empty() && !home.empty()) {
            path = home / names[index];
        }
        if (!path.empty()) {
            directories.emplace_back(names[index], std::move(path));
        }
    }
    return directories;
}

/**
 * @brief Read file metadata and publish only a successfully enumerated folder.
 * @param path File path or resource identifier.
 * @param stop Stop.
 * @return Filesystem error, or a clear error code on success.
 */
std::error_code FilePickerModel::Read(const std::filesystem::path& path, std::stop_token stop) {
    namespace fs = std::filesystem;
    std::error_code error;
    auto            directory = fs::canonical(path, error);
    if (error) {
        return error;
    }
    std::vector<PickerEntry>     entries;
    const fs::directory_iterator end;
    for (fs::directory_iterator cursor(directory, error); !error && cursor != end;
         cursor.increment(error)) {
        if (stop.stop_requested()) {
            return std::make_error_code(std::errc::operation_canceled);
        }
        std::error_code metadata;
        const auto      status = cursor->status(metadata);
        if (metadata || (!fs::is_directory(status) && !fs::is_regular_file(status))) {
            continue;
        }
        auto filename = cursor->path().filename();
        auto name     = PickerPathText(filename);
        bool hidden   = name.starts_with('.');
#if defined(_WIN32)
        const auto flags = GetFileAttributesW(cursor->path().c_str());
        hidden |= flags != INVALID_FILE_ATTRIBUTES &&
                  (flags & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
#endif
        PickerEntry entry{
            .filename_  = std::move(filename),
            .name_      = name,
            .key_       = Fold(name),
            .directory_ = fs::is_directory(status),
            .hidden_    = hidden};
        const auto time = cursor->last_write_time(metadata);
        if (!metadata) {
            entry.modified_ = time;
        }
        if (!entry.directory_) {
            const auto size = cursor->file_size(metadata);
            if (!metadata) {
                entry.bytes_ = size;
            }
        }
        entries.push_back(std::move(entry));
    }
    if (!error) {
        directory_ = std::move(directory);
        entries_   = std::move(entries);
        visible_.clear();
    }
    return error;
}

/**
 * @brief Apply filename search, hidden settings and a directory-first sort.
 * @param query Query.
 * @param hidden Hidden.
 * @param directoriesOnly Directories only.
 * @param filter Filter.
 * @param allowed Allowed.
 * @param sort Requested column order.
 * @param reverse Whether to traverse in reverse order.
 */
void FilePickerModel::Project(
    std::string_view             query,
    bool                         hidden,
    bool                         directoriesOnly,
    const FilePickerFilter*      filter,
    std::span<const std::string> allowed,
    PickerSort                   sort,
    bool                         reverse) {
    const auto needle     = Fold(query);
    const auto restricted = CompileSuffixes(allowed, false);
    const auto active     = filter ? CompileSuffixes(filter->extensions_, true) : std::nullopt;
    visible_.clear();
    visible_.reserve(entries_.size());
    for (std::size_t index = 0; index < entries_.size(); ++index) {
        const auto& entry = entries_[index];
        if ((hidden || !entry.hidden_) && entry.key_.find(needle) != std::string::npos &&
            (entry.directory_ || (!directoriesOnly && MatchesSuffix(entry.key_, restricted) &&
                                  MatchesSuffix(entry.key_, active)))) {
            visible_.push_back(index);
        }
    }
    Sort(sort, reverse);
}

/**
 * @brief Sort only the existing projection. The underlying entries retain their addresses.
 * @param sort Requested column order.
 * @param reverse Whether to traverse in reverse order.
 */
void FilePickerModel::Sort(PickerSort sort, bool reverse) {
    std::ranges::sort(visible_, [&](auto lhs, auto rhs) {
        const auto& a = entries_[lhs];
        const auto& b = entries_[rhs];
        if (a.directory_ != b.directory_) {
            return a.directory_;
        }
        if (sort == PickerSort::MODIFIED && a.modified_ != b.modified_) {
            return reverse ? a.modified_ > b.modified_ : a.modified_ < b.modified_;
        }
        if (sort == PickerSort::SIZE && a.bytes_ != b.bytes_) {
            return reverse ? a.bytes_ > b.bytes_ : a.bytes_ < b.bytes_;
        }
        if (a.key_ != b.key_) {
            return reverse ? a.key_ > b.key_ : a.key_ < b.key_;
        }
        return a.name_ < b.name_;
    });
}

/**
 * @brief Return metadata for the supplied native leaf in this snapshot.
 * @param filename Filename.
 * @return Matching entry, or null if absent.
 */
const PickerEntry* FilePickerModel::Find(const std::filesystem::path& filename) const {
    const auto entry = std::ranges::find(entries_, filename, &PickerEntry::filename_);
    return entry == entries_.end() ? nullptr : &*entry;
}

}
