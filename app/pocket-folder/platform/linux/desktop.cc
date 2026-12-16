/**
 * @file desktop.cc
 * @brief Linux installation paths, language, file-manager handoff and XDG login setting.
 */

#include "../runtime.h"
#include <components/platform/backend/backend.h>

#include <cstdlib>
#include <fstream>
#include <unistd.h>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Query installed physical memory for the per-disk automatic cache policy.
 * @return Bytes of physical memory or zero when unavailable.
 */
std::uint64_t PhysicalMemory() noexcept {
    /*
     * A failed sysconf query returns -1. Reject it before unsigned conversion.
     */
    const auto pages = sysconf(_SC_PHYS_PAGES);
    const auto size  = sysconf(_SC_PAGESIZE);
    return pages > 0 && size > 0 ? static_cast<std::uint64_t>(pages) * size : 0;
}

namespace {

/**
 * @brief Resolve an XDG base directory while rejecting relative environment values.
 * @param variable XDG environment key.
 * @param fallback Default path relative to HOME.
 * @return Absolute location or empty when no home is available.
 */
std::filesystem::path Base(const char* variable, const char* fallback) {
    if (const char* value = std::getenv(variable);
        value && std::filesystem::path(value).is_absolute()) {
        return value;
    }
    const auto* home = std::getenv("HOME");
    return home && std::filesystem::path(home).is_absolute()
               ? std::filesystem::path(home) / fallback
               : std::filesystem::path{};
}

/**
 * @brief Resolve the application file independently of the shell's working directory.
 * @return Absolute executable path.
 */
std::filesystem::path Executable() {
    std::error_code error;
    return std::filesystem::read_symlink("/proc/self/exe", error);
}

/**
 * @brief Locate the current user's XDG autostart file.
 * @return Absolute path or an empty value.
 */
std::filesystem::path LoginFile() {
    const auto root = Base("XDG_CONFIG_HOME", ".config");
    return root.empty() ? root : root / "autostart" / "com.xos.pocketfolder.desktop";
}

/**
 * @brief Encode the executable as a single Desktop Entry argument with no field expansion.
 * @return Login definition, or empty if the path cannot be represented safely.
 */
std::string Definition() {
    const auto file = Executable();
    if (!file.is_absolute()) {
        return {};
    }
    std::string argument;
    for (char c : file.native()) {
        if (static_cast<unsigned char>(c) < 32) {
            return {};
        }
        if (c == '%') {
            argument.push_back('%');
        } else if (c == '\\') {
            argument += "\\\\\\\\";
            continue;
        } else if (c == '"' || c == '$' || c == 96) {
            argument += "\\\\";
        }
        argument.push_back(c);
    }
    return "[Desktop Entry]\nType=Application\nName=PocketFolder\nTerminal=false\nExec=\"" +
           argument + "\"\n";
}

}  // namespace

/**
 * @brief Locate installed resources.
 * @return Assets beside the executable.
 */
std::filesystem::path Assets() {
    return Executable().parent_path() / "assets";
}

/**
 * @brief Choose the XDG data root for persistent application settings.
 * @return Absolute folder or empty when unavailable.
 */
std::filesystem::path Profile() {
    const auto path = Base("XDG_DATA_HOME", ".local/share");
    return path.empty() ? path : path / "pocket-folder";
}

/**
 * @brief Locate the system desktop for one-click workspace access.
 * @return Desktop path or empty if unavailable.
 */
std::filesystem::path DesktopDirectory() {
    const char* home = std::getenv("HOME");
    if (!home || !std::filesystem::path(home).is_absolute()) {
        return {};
    }
    std::ifstream              config(Base("XDG_CONFIG_HOME", ".config") / "user-dirs.dirs");
    constexpr std::string_view prefix = "XDG_DESKTOP_DIR=\"";
    for (std::string line; std::getline(config, line);) {
        if (line.starts_with(prefix) && line.ends_with('"') && line.size() > prefix.size()) {
            auto value = line.substr(prefix.size(), line.size() - prefix.size() - 1);
            if (value.starts_with("$HOME/")) {
                value.replace(0, 5, home);
            }
            const std::filesystem::path path(value);
            return path.is_absolute() && path != home && path != std::filesystem::path(home) / ""
                       ? path
                       : std::filesystem::path{};
        }
    }
    return std::filesystem::path(home) / "Desktop";
}

/**
 * @brief Respect Linux locale override precedence.
 * @return Supported language identifier.
 */
std::string Language() {
    for (auto key : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        if (const char* locale = std::getenv(key); locale && *locale) {
            return std::string_view(locale).starts_with("zh") ? "zh" : "en";
        }
    }
    return "en";
}

/**
 * @brief Read the exact login definition without claiming third-party or modified files.
 * @return Effective state of this application's XDG entry.
 */
LoginState LoginStatus() {
    const auto path  = LoginFile();
    const auto entry = Definition();
    if (path.empty() || entry.empty()) {
        return LoginState::UNAVAILABLE;
    }
    std::error_code error;
    const auto      status = std::filesystem::symlink_status(path, error);
    if (status.type() == std::filesystem::file_type::not_found) {
        return LoginState::DISABLED;
    }
    if (error || !std::filesystem::is_regular_file(status) ||
        std::filesystem::file_size(path, error) != entry.size()) {
        return LoginState::UNAVAILABLE;
    }
    std::ifstream input(path, std::ios::binary);
    std::string   bytes(entry.size(), '\0');
    return input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) && bytes == entry
               ? LoginState::ENABLED
               : LoginState::UNAVAILABLE;
}

/**
 * @brief Change only the login file belonging to this executable at the user's request.
 * @param enabled Whether the switch should be on.
 * @return True when the requested state is effective.
 */
bool SetLoginEnabled(bool enabled) {
    const auto before = LoginStatus();
    if (before == LoginState::UNAVAILABLE) {
        return false;
    }
    if ((before == LoginState::ENABLED) == enabled) {
        return true;
    }
    const auto      path = LoginFile();
    std::error_code error;
    if (!enabled) {
        return std::filesystem::remove(path, error) && !error;
    }
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
        return false;
    }
    auto temp = path.string() + ".XXXXXX";
    int  file = mkstemp(temp.data());
    if (file < 0) {
        return false;
    }
    const auto bytes   = Definition();
    const auto written = write(file, bytes.data(), bytes.size());
    const bool ok      = close(file) == 0 && !bytes.empty() &&
                         written == static_cast<ssize_t>(bytes.size()) &&
                         link(temp.c_str(), path.c_str()) == 0;
    (void)unlink(temp.c_str());
    return ok && LoginStatus() == LoginState::ENABLED;
}

/**
 * @brief XDG entries do not have a separate system approval dialog.
 */
void ReviewLogin() {
}

/**
 * @brief Show a mounted directory in the desktop's default file manager.
 * @param path UTF-8 filesystem path.
 * @return True if the system accepted the open request.
 */
bool ShowFolder(const std::string& path) {
    const std::filesystem::path folder(path);
    std::error_code             error;
    if (!folder.is_absolute() || !std::filesystem::is_directory(folder, error)) {
        return false;
    }
    auto backend = XOS::Platform::CreateBackend();
    return backend && std::holds_alternative<std::monostate>(backend->OpenPath(folder));
}

}  // namespace XOS::PocketFolder::Platform
