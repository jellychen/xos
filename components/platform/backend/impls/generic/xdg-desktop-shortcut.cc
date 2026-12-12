/**
 * @file xdg-desktop-shortcut.cc
 * @brief Publishes shortcuts for freedesktop-compatible Unix desktops.
 */

#include "../../desktop-shortcut-internal.h"
#include "../../backend-internal.h"
#include "xdg-desktop-entry.h"
#include "xdg-file.h"

#if defined(NXR_PLATFORM_PORTABLE)
#include <cstdlib>
#else
#include "common/files/temporary-directory.h"
#endif

#include <fcntl.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include <algorithm>
#include <cerrno>
#include <utility>

namespace XOS::Platform::Internal {
namespace {

using Path = std::filesystem::path;

/**
 * @brief Recognizes the launchable types in a freedesktop entry.
 * @param body UTF-8 desktop entry contents.
 * @return True if the main group defines a launchable application or link.
 */
bool IsDesktopEntry(std::string_view body) {
    bool             mainGroup = false;
    std::string_view type;
    bool             exec = false;
    bool             url  = false;
    while (!body.empty()) {
        const auto end  = body.find('\n');
        auto       line = body.substr(0, end);
        body.remove_prefix(end == body.npos ? body.size() : end + 1);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (line.starts_with('[')) {
            if (mainGroup) {
                break;
            }
            mainGroup = line == "[Desktop Entry]";
        } else if (mainGroup) {
            if (line.starts_with("Type=")) {
                type = line.substr(5);
            } else if (line.starts_with("Exec=")) {
                exec = line.size() > 5;
            } else if (line == "DBusActivatable=true") {
                exec = true;
            } else if (line.starts_with("URL=")) {
                url = line.size() > 4;
            }
        }
    }
    return (type == "Application" && exec) || (type == "Link" && url);
}

/**
 * @brief Locates the current executable using procfs where the system exposes it.
 * @return Absolute executable path or a diagnostic requesting an explicit target.
 */
Result<Path> RunningExecutable() {
#if defined(__linux__)
    constexpr auto procPath = "/proc/self/exe";
#elif defined(__sun)
    constexpr auto procPath = "/proc/self/path/a.out";
#else
    constexpr auto procPath = "/proc/curproc/file";
#endif
    std::error_code error;
    auto            target = std::filesystem::read_symlink(procPath, error);
    if (error || !target.is_absolute()) {
        return Unavailable("The running executable could not be resolved; provide a target path");
    }
    return target;
}

/**
 * @brief Publishes a complete launcher without replacing a competing desktop entry.
 * @param staged Complete temporary file on the desktop filesystem.
 * @param destination Final desktop entry path.
 * @return Native publication error, or an empty code on success.
 */
std::error_code PublishLauncher(const Path& staged, const Path& destination) {
#if defined(SYS_renameat2)
    constexpr unsigned int kRenameNoReplace = 1;
    if (syscall(
            SYS_renameat2,
            AT_FDCWD,
            staged.c_str(),
            AT_FDCWD,
            destination.c_str(),
            kRenameNoReplace) == 0) {
        return {};
    }
    const int failure = errno;
    if (failure != ENOSYS && failure != EINVAL && failure != EOPNOTSUPP) {
        return {failure, std::generic_category()};
    }
#endif
    // A hard link also publishes atomically and never follows a destination symlink.
    std::error_code error;
    std::filesystem::create_hard_link(staged, destination, error);
    return error;
}

/**
 * @brief Writes an executable freedesktop desktop-entry file.
 * @param executable Absolute path of the executable to launch.
 * @param name User-visible shortcut name.
 * @param destination Absolute path of the desktop entry.
 * @return Success after the complete file becomes visible or a portable error.
 */
ActionResult WriteLauncher(const Path& executable, std::string_view name, const Path& destination) {
    const auto& path = executable.native();
    if (!ValidNativeText(path) || std::any_of(path.begin(), path.end(), [](unsigned char c) {
            return c < 32 || c == 127 || c == '=';
        })) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "The target cannot be encoded as a desktop executable"};
    }

    std::string entry = "[Desktop Entry]\nType=Application\nTerminal=false\nName=";
    entry += name;
    entry += "\nExec=" + DesktopExec(executable) + "\n";
#if defined(NXR_PLATFORM_PORTABLE)
    /*
     * Stage on the same filesystem so a hard link can publish the complete entry without
     * replacing a competing launcher. Always remove the staging name, including on errors.
     */
    auto temporary = (destination.parent_path() / ".nxr-shortcut-XXXXXX").string();
    int  fd        = mkstemp(temporary.data());
    if (fd < 0) {
        return FileError({errno, std::generic_category()});
    }
    Common::ScopeExit cleanup([&]() noexcept {
        if (fd >= 0) {
            close(fd);
        }
        unlink(temporary.c_str());
    });
    std::string_view  remaining(entry);
    while (!remaining.empty()) {
        const auto count = write(fd, remaining.data(), remaining.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return FileError({count == 0 ? EIO : errno, std::generic_category()});
        }
        remaining.remove_prefix(static_cast<std::size_t>(count));
    }
    if (fchmod(fd, S_IRWXU) != 0 || close(std::exchange(fd, -1)) != 0) {
        return FileError({errno, std::generic_category()});
    }
    const auto error = PublishLauncher(temporary, destination);
#else
    auto directory = XOS::Common::TemporaryDirectory::Create(destination.parent_path());
    if (!directory) {
        return FileError(directory.GetError());
    }
    const auto staged = directory.GetValue().Path() / "launcher.desktop";
    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(entry.data()), entry.size());
    if (const auto saved = XOS::Common::WriteFileAtomically(staged, bytes); !saved) {
        return FileError(saved.GetError());
    }
    // Keep desktop trust decisions with the shell. The file itself must be executable.
    std::error_code error;
    std::filesystem::permissions(
        staged, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add, error);
    if (!error) {
        error = PublishLauncher(staged, destination);
    }
#endif
    return error ? ActionResult(DesktopShortcutFileError(error)) : ActionResult(std::monostate{});
}

}  // namespace

/**
 * @brief Checks whether the user's XDG desktop is configured and present.
 * @param backend Backend with desktop directory lookup.
 * @return Availability of the desktop directory.
 */
Availability QueryNativeDesktopShortcut(const Backend& backend) {
    const auto  desktop = ResolveShortcutDesktop(backend);
    const auto* error   = std::get_if<Error>(&desktop);
    return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
}

/**
 * @brief Checks for a named symlink or a freedesktop launcher in the XDG desktop.
 * @param backend Backend with desktop directory lookup.
 * @param name Shortcut name supplied at creation.
 * @return True for a named shortcut, false if absent, or a read error.
 */
Result<bool> ReadNativeDesktopShortcut(const Backend& backend, std::string_view name) {
    const auto desktop = ResolveShortcutDesktop(backend);
    if (const auto* error = std::get_if<Error>(&desktop)) {
        return *error;
    }
    const auto candidate = std::get<Path>(desktop) / name;
    const auto link      = ShortcutEntryStatus(candidate);
    if (const auto* error = std::get_if<Error>(&link)) {
        return *error;
    }
    if (std::filesystem::is_symlink(std::get<std::filesystem::file_status>(link))) {
        return true;
    }

    const auto launcher = std::get<Path>(desktop) / (std::string(name) + ".desktop");
    const auto entry    = ShortcutEntryStatus(launcher);
    if (const auto* error = std::get_if<Error>(&entry)) {
        return *error;
    }
    const auto status = std::get<std::filesystem::file_status>(entry);
    if (std::filesystem::is_symlink(status)) {
        return true;
    }
    if (!std::filesystem::is_regular_file(status)) {
        return false;
    }
    constexpr std::size_t kMaximumEntrySize = 256 * 1024;
    const auto            contents          = ReadXdgFile(launcher, kMaximumEntrySize);
    if (!contents) {
        const auto& error = contents.GetError();
        if (error == std::errc::no_such_file_or_directory) {
            return false;
        }
        return FileError(error);
    }
    const auto& bytes = contents.GetValue();
    return !bytes.empty() &&
           IsDesktopEntry({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

/**
 * @brief Creates a desktop launcher for executables or a filesystem link for local data.
 * @param backend Backend with desktop directory lookup.
 * @param options Validated shortcut name and optional target.
 * @return Created location or a portable system error.
 */
Result<DesktopShortcutResult> CreateNativeDesktopShortcut(
    const Backend&                backend,
    const DesktopShortcutOptions& options) {
    const auto desktop = ResolveShortcutDesktop(backend);
    if (const auto* error = std::get_if<Error>(&desktop)) {
        return *error;
    }
    const auto target =
        options.target_.empty() ? RunningExecutable() : Result<Path>(options.target_);
    if (const auto* error = std::get_if<Error>(&target)) {
        return *error;
    }
    const auto& path   = std::get<Path>(target);
    const auto  status = CheckShortcutTarget(path);
    if (const auto* error = std::get_if<Error>(&status)) {
        return *error;
    }
    auto       destination = std::get<Path>(desktop) / options.name_;
    const bool executable =
        std::filesystem::is_regular_file(std::get<std::filesystem::file_status>(status)) &&
        access(path.c_str(), X_OK) == 0;
    if (executable) {
        destination += ".desktop";
        if (auto        written = WriteLauncher(path, options.name_, destination);
            const auto* error   = std::get_if<Error>(&written)) {
            return *error;
        }
    } else {
        std::error_code error;
        std::filesystem::create_symlink(path, destination, error);
        if (error) {
            return DesktopShortcutFileError(error);
        }
    }
    return DesktopShortcutResult{DesktopShortcutState::CREATED, std::move(destination)};
}

}  // namespace XOS::Platform::Internal
