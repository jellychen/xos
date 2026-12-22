/**
 * @file path.cc
 * @brief Implements common path validation and native containment checks.
 */

#include "path.h"
#include "common/strings/utf8.h"

#include <algorithm>

namespace XOS::Rof::Detail {

#if defined(_WIN32) && !defined(__CYGWIN__)
/**
 * @brief Reject Windows device names and components that Win32 would trim or reinterpret.
 * @param name Validated UTF-8 basename of one archive entry.
 * @return True if the basename is safe to create with normal Windows path resolution.
 */
bool IsNativeName(std::string_view name) {
    if (name.empty() || name.back() == '.' || name.back() == ' ' ||
        name.find_first_of(":<>\"|?*") != std::string_view::npos ||
        std::any_of(name.begin(), name.end(), [](unsigned char byte) { return byte < 32; })) {
        return false;
    }

    // Device names also match ahead of an extension, including the superscript COM/LPT suffixes.
    std::string stem(name.substr(0, name.find('.')));
    while (!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
    }
    for (auto& byte : stem) {
        if (byte >= 'a' && byte <= 'z') {
            byte -= 'a' - 'A';
        }
    }
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" ||
        stem == "CONOUT$") {
        return false;
    }
    if (stem.starts_with("COM") || stem.starts_with("LPT")) {
        const auto suffix = std::string_view(stem).substr(3);
        if ((suffix.size() == 1 && suffix.front() >= '0' && suffix.front() <= '9') ||
            suffix == "\xc2\xb9" || suffix == "\xc2\xb2" || suffix == "\xc2\xb3") {
            return false;
        }
    }
    return true;
}
#endif

/**
 * @brief Convert a UTF-8 string view to a borrowed byte view.
 * @param path UTF-8 path storage owned by the caller.
 * @return View into the same bytes.
 */
std::string_view Utf8Bytes(std::u8string_view path) noexcept {
    return {reinterpret_cast<const char*>(path.data()), path.size()};
}

/**
 * @brief Construct a native path from UTF-8 bytes.
 * @param path Valid UTF-8 path spelling.
 * @return Owned native path.
 */
std::filesystem::path PathFromUtf8(std::string_view path) {
#if defined(_WIN32) && !defined(__CYGWIN__)
    // A char8_t source selects UTF-8 rather than the process code page.
    return std::filesystem::path(std::u8string(path.begin(), path.end()));
#else
    return std::filesystem::path(path);
#endif
}

/**
 * @brief Locate the component following the last slash.
 * @param path Slash-delimited virtual path.
 * @return Borrowed last component.
 */
std::string_view BaseName(std::string_view path) noexcept {
    const auto slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

/**
 * @brief Reject ambiguous spellings before any archive or native path lookup.
 * @param path Nonempty relative UTF-8 path.
 * @return True for a valid slash-delimited entry name.
 */
bool IsRelativePath(std::string_view path) noexcept {
    if (path.empty() || path.back() == '/' ||
        path.find_first_of(std::string_view{"\\:\0", 3}) != std::string_view::npos ||
        !XOS::Common::IsValidUtf8(path)) {
        return false;
    }

    // Check components individually so a dot inside an ordinary name is preserved.
    while (!path.empty()) {
        const auto separator = path.find('/');
        const auto component = path.substr(0, separator);
        if (component.empty() || component == "." || component == "..") {
            return false;
        }
        if (separator == std::string_view::npos) {
            break;
        }
        path.remove_prefix(separator + 1);
    }
    return true;
}

/**
 * @brief Compare whole native path components to enforce the directory boundary.
 * @param directory Canonical native root.
 * @param path Canonical native candidate.
 * @return True when all root components match the start of the candidate.
 */
bool ContainsPath(const std::filesystem::path& directory, const std::filesystem::path& path) {
    return std::mismatch(directory.begin(), directory.end(), path.begin(), path.end()).first ==
           directory.end();
}

}  // namespace XOS::Rof::Detail
