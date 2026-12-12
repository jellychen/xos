/**
 * @file posix-directories.cc
 * @brief Resolves Unix home and XDG directories without evaluating session configuration as code.
 */

#include "posix-directories.h"
#include "../../backend-internal.h"

#if !defined(NXR_PLATFORM_GENERIC_ONLY) &&                                            \
    (defined(__unix__) || defined(__unix) || defined(__CYGWIN__) || defined(__sun) || \
     defined(__HAIKU__) || defined(_AIX)) &&                                          \
    !defined(__APPLE__) && !defined(__ANDROID__) && !defined(__OHOS__) &&             \
    !defined(__EMSCRIPTEN__) && !defined(__wasi__) &&                                 \
    __has_include(<sys/stat.h>) && __has_include(<fcntl.h>) && __has_include(<unistd.h>)
#define NXR_PLATFORM_HAS_POSIX_DIRECTORIES

#include "xdg-file.h"
#if !defined(NXR_PLATFORM_PORTABLE)
#include "common/thread/scoped-blocking-call.h"
#endif

#include <array>
#include <cerrno>
#include <cstdlib>
#if __has_include(<pwd.h>)
#include <pwd.h>
#define NXR_PLATFORM_HAS_PASSWD
#endif
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace XOS::Platform::Internal {
namespace {

using Path = std::filesystem::path;

#ifdef NXR_PLATFORM_HAS_POSIX_DIRECTORIES
/**
 * @brief Reads an absolute environment path and discards relative overrides.
 * @param variable Null-terminated environment key.
 * @return An absolute path or an empty path.
 */
Path AbsoluteEnvironment(const char* variable) {
    if (const char* raw = std::getenv(variable)) {
        Path value(raw);
        if (value.is_absolute()) {
            return value;
        }
    }
    return {};
}

/**
 * @brief Reads the process home, falling back to the effective user's account record.
 * @return Absolute home directory or an empty path.
 */
Path PosixHome() {
    if (auto home = AbsoluteEnvironment("HOME"); !home.empty()) {
        return home;
    }
#if defined(NXR_PLATFORM_HAS_PASSWD)
#if !defined(NXR_PLATFORM_PORTABLE)
    const XOS::Common::ScopedBlockingCall blocking(XOS::Common::BlockingType::MAY_BLOCK);
#endif
    constexpr std::size_t kLimit = 1024 * 1024;
    for (std::vector<char> buffer(1024); buffer.size() <= kLimit;
         buffer.resize(buffer.size() * 2)) {
        struct passwd  account{};
        struct passwd* found = nullptr;
        const int status = getpwuid_r(geteuid(), &account, buffer.data(), buffer.size(), &found);
        if (!status && found && found->pw_dir) {
            Path home(found->pw_dir);
            return home.is_absolute() ? std::move(home) : Path{};
        }
        if (status != ERANGE) {
            break;
        }
    }
#endif
    return {};
}

/**
 * @brief Removes horizontal whitespace around an XDG setting.
 * @param text Borrowed contents of a configuration line.
 * @return The trimmed view.
 */
std::string_view Trim(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r";
    const auto                 first  = text.find_first_not_of(kSpace);
    return first == text.npos ? std::string_view{}
                              : text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

/**
 * @brief Decodes the XDG absolute or home-relative quoted path format.
 * @param text Right-hand side of a user directory setting.
 * @param home Absolute home for a leading dollar-HOME token.
 * @return An absolute path or no value for invalid or unsupported syntax.
 */
std::optional<Path> DecodeDirectory(std::string_view text, const Path& home) {
    text = Trim(text);
    if (!text.starts_with('"')) {
        return std::nullopt;
    }
    text.remove_prefix(1);
    const bool fromHome = text.starts_with("$HOME/") || text.starts_with("$HOME\"");
    if (fromHome) {
        if (home.empty()) {
            return std::nullopt;
        }
        text.remove_prefix(5);
    } else if (!text.starts_with('/')) {
        return std::nullopt;
    }
    std::string value = fromHome ? home.native() : std::string{};
    while (!text.empty()) {
        const char byte = text.front();
        text.remove_prefix(1);
        if (byte == '"') {
            text = Trim(text);
            if (text.empty() || text.starts_with('#')) {
                return Path(std::move(value));
            }
            break;
        }
        if (byte == '\\' && !text.empty() &&
            std::string_view("\\\"$`").find(text.front()) != std::string_view::npos) {
            value.push_back(text.front());
            text.remove_prefix(1);
        } else if (byte == '$' || byte == '`' || byte == '\0') {
            break;
        } else {
            value.push_back(byte);
        }
    }
    return std::nullopt;
}

/**
 * @brief Looks up a user directory in the bounded XDG settings file.
 * @param key Name of the setting to read.
 * @param home Current user's home.
 * @return Configured path, an empty optional when absent, or a file read error.
 */
Result<std::optional<Path>> ConfiguredDirectory(std::string_view key, const Path& home) {
    const auto config = PosixDirectoryBase("XDG_CONFIG_HOME", ".config");
    if (config.empty()) {
        return std::nullopt;
    }
    constexpr std::size_t kMaxConfigBytes = 64 * 1024;
    const auto            file            = ReadXdgFile(config / "user-dirs.dirs", kMaxConfigBytes);
    if (!file) {
        const auto error = file.GetError();
        if (error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory) {
            return std::nullopt;
        }
        return FileError(error);
    }
    const auto& bytes = file.GetValue();
    if (bytes.empty()) {
        return std::nullopt;
    }
    std::optional<Path> configured;
    std::string_view    remaining(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    while (!remaining.empty()) {
        const auto newline = remaining.find('\n');
        const auto line    = Trim(remaining.substr(0, newline));
        const auto equal   = line.find('=');
        if (equal != line.npos && Trim(line.substr(0, equal)) == key) {
            if (auto path = DecodeDirectory(line.substr(equal + 1), home)) {
                configured = std::move(path);
            }
        }
        remaining.remove_prefix(newline == remaining.npos ? remaining.size() : newline + 1);
    }
    return configured;
}

/**
 * @brief Resolves one XDG user directory and honors the explicitly disabled home mapping.
 * @param directory Portable user-directory kind.
 * @return Configured path, existing conventional folder, or a support or access error.
 */
Result<Path> PosixUserDirectory(Directory directory) {
    // The XDG configuration keys and standard directory spellings are independent of app ID.
    using Location = std::pair<std::string_view, std::string_view>;
    Location location;
    switch (directory) {
    case Directory::DOWNLOADS:    location = {"XDG_DOWNLOAD_DIR", "Downloads"}; break;
    case Directory::DESKTOP:      location = {"XDG_DESKTOP_DIR", "Desktop"}; break;
    case Directory::DOCUMENTS:    location = {"XDG_DOCUMENTS_DIR", "Documents"}; break;
    case Directory::PICTURES:     location = {"XDG_PICTURES_DIR", "Pictures"}; break;
    case Directory::MUSIC:        location = {"XDG_MUSIC_DIR", "Music"}; break;
    case Directory::VIDEOS:       location = {"XDG_VIDEOS_DIR", "Videos"}; break;
    case Directory::PUBLIC_SHARE: location = {"XDG_PUBLICSHARE_DIR", "Public"}; break;
    case Directory::TEMPLATES:    location = {"XDG_TEMPLATES_DIR", "Templates"}; break;
    default:                      return Unsupported();
    }
    const auto home       = PosixHome();
    auto       configured = ConfiguredDirectory(location.first, home);
    if (auto* error = std::get_if<Error>(&configured)) {
        return std::move(*error);
    }
    if (auto& path = std::get<std::optional<Path>>(configured)) {
        if (!home.empty() &&
            path->lexically_normal().lexically_relative(home.lexically_normal()) == ".") {
            return Unsupported();
        }
        return std::move(*path);
    }
    // A headless account may never have created desktop folders.
    if (!home.empty()) {
        auto            path = home / location.second;
        std::error_code error;
        if (std::filesystem::is_directory(path, error)) {
            return path;
        }
        if (error && error != std::errc::no_such_file_or_directory &&
            error != std::errc::not_a_directory) {
            return FileError(error);
        }
    }
    return Unavailable("The XDG user directory is not configured");
}
#endif

}  // namespace

/**
 * @brief Resolves a base from the environment or the current home directory.
 * @param variable Environment key containing the XDG override.
 * @param relative Home-relative default.
 * @return An absolute directory or an empty path.
 */
Path PosixDirectoryBase(
    [[maybe_unused]] const char* variable,
    [[maybe_unused]] const char* relative) {
#ifdef NXR_PLATFORM_HAS_POSIX_DIRECTORIES
    if (auto base = AbsoluteEnvironment(variable); !base.empty()) {
        return base;
    }
    const auto home = PosixHome();
    return home.empty() ? Path{} : home / relative;
#else
    return {};
#endif
}

/**
 * @brief Resolves Unix account and XDG storage locations.
 * @param directory Portable directory kind.
 * @param appId Application identifier for per-app locations.
 * @return An absolute path or a portable error.
 */
Result<Path> ResolvePosixDirectory(
    [[maybe_unused]] Directory        directory,
    [[maybe_unused]] std::string_view appId) {
#ifdef NXR_PLATFORM_HAS_POSIX_DIRECTORIES
    Path root;
    switch (directory) {
    case Directory::HOME: root = PosixHome(); break;
    case Directory::LOCAL_APP_DATA:
        root = PosixDirectoryBase("XDG_DATA_HOME", ".local/share");
        break;
    case Directory::RUNTIME: {
        root = AbsoluteEnvironment("XDG_RUNTIME_DIR");
        struct stat info{};
        if (root.empty() || stat(root.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) ||
            info.st_uid != geteuid() || (info.st_mode & 0777) != 0700) {
            return Unavailable("A private XDG runtime directory is unavailable");
        }
        break;
    }
    case Directory::CACHE:         root = PosixDirectoryBase("XDG_CACHE_HOME", ".cache"); break;
    case Directory::CONFIGURATION: root = PosixDirectoryBase("XDG_CONFIG_HOME", ".config"); break;
    case Directory::DATA:          root = PosixDirectoryBase("XDG_DATA_HOME", ".local/share"); break;
    case Directory::STATE:         root = PosixDirectoryBase("XDG_STATE_HOME", ".local/state"); break;
    default:                       return PosixUserDirectory(directory);
    }
    if (root.empty()) {
        return Unavailable("The Unix directory base is unavailable");
    }
    if (directory == Directory::CACHE || directory == Directory::CONFIGURATION ||
        directory == Directory::DATA || directory == Directory::STATE) {
        if (!ValidApplicationId(appId)) {
            return Unavailable("A valid application ID is required");
        }
        root /= appId;
    }
    return root;
#else
    return Unsupported();
#endif
}

}  // namespace XOS::Platform::Internal
