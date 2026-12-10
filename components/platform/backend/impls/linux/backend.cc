/**
 * @file backend.cc
 * @brief Implements system operations and owns subprocesses on Linux.
 */

#include "../../proc-memory.h"
#include "../generic/posix-directories.h"
#include "../generic/xdg-desktop-entry.h"
#include "command-output.h"
#include "commands.h"
#include "power-method.h"
#include "common/files/util.h"
#include "common/functional/scope-exit.h"
#include "common/strings/ascii.h"

#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <vector>

extern char** environ;

namespace XOS::Platform {
namespace {

using namespace Internal;
using Path = std::filesystem::path;

/**
 * @brief Reads configuration from the process environment.
 * @param name Name of the object looked up by the operation.
 * @return A view of the process environment value, or an empty view when absent.
 */
std::string_view Environment(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

/**
 * @brief Checks whether the host advertises a desktop session.
 * @return True when a supported display environment variable is set.
 */
bool HasDesktop() {
    return !Environment("DISPLAY").empty() || !Environment("WAYLAND_DISPLAY").empty();
}

/**
 * @brief Searches only absolute PATH entries for an executable system helper.
 * @param name Name of the object looked up by the operation.
 * @return The absolute executable path, or an empty path when no candidate is usable.
 */
Path FindCommand(std::string_view name) {
    auto search = Environment("PATH");
    while (!search.empty()) {
        const auto colon = search.find(':');
        Path       directory(search.substr(0, colon));
        if (directory.is_absolute()) {
            auto        file = directory / name;
            struct stat info{};
            if (stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
                access(file.c_str(), X_OK) == 0) {
                return file;
            }
        }
        if (colon == std::string_view::npos) {
            break;
        }
        search.remove_prefix(colon + 1);
    }
    return {};
}

/**
 * @brief Reaps the specific subprocess and returns its exit status.
 * @param child Process ID of the owned subprocess.
 * @return The child exit status, or a failure sentinel if it did not exit normally.
 */
int WaitForChild(pid_t child) {
    int   status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    return waited == child && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/**
 * @brief Starts an executable directly with an optional stable locale for machine-readable output.
 * @param command Resolved absolute path of the local executable.
 * @param arguments Arguments passed to the helper without shell interpretation.
 * @param actions Optional posix_spawn file actions for the child.
 * @param machineOutput Whether to use a stable locale for parsing helper output.
 * @param attributes Optional attributes applied to the new process.
 * @return The child process ID or an error starting it.
 */
Result<pid_t> Spawn(
    const Path&                       command,
    const std::vector<std::string>&   arguments,
    const posix_spawn_file_actions_t* actions       = nullptr,
    bool                              machineOutput = false,
    const posix_spawnattr_t*          attributes    = nullptr) {
    if (command.empty()) {
        return Unavailable("The system helper is unavailable");
    }
    std::vector<char*> argv{const_cast<char*>(command.c_str())};
    for (const auto& argument : arguments) {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);
    std::vector<char*> helperEnv;
    char               locale[] = "LC_ALL=C";
    if (machineOutput) {
        for (auto entry = environ; *entry; ++entry) {
            if (!std::string_view(*entry).starts_with("LC_ALL=")) {
                helperEnv.push_back(*entry);
            }
        }
        helperEnv.push_back(locale);
        helperEnv.push_back(nullptr);
    }
    pid_t     child;
    const int error = posix_spawn(
        &child,
        command.c_str(),
        actions,
        attributes,
        argv.data(),
        machineOutput ? helperEnv.data() : environ);
    if (error) {
        return FileError({error, std::generic_category()});
    }
    return child;
}

/**
 * @brief Starts a desktop helper and arranges for its child process to be reaped.
 * @param command Executable or native command to dispatch.
 * @param arguments Arguments passed to the helper without shell interpretation.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult Launch(const Path& command, const std::vector<std::string>& arguments) {
    auto result = Spawn(command, arguments);
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto child = std::get<pid_t>(result);
    try {
        std::thread([child] { WaitForChild(child); }).detach();
    } catch (const std::system_error&) {
        if (WaitForChild(child) != 0) {
            return Unavailable("The system helper could not open the requested destination");
        }
    }
    return std::monostate{};
}

struct SettingsCommand {
    Path                     executable_;
    std::vector<std::string> arguments_;
};

/**
 * @brief Maps supported Linux settings pages to their GNOME panel names.
 * @param page Requested settings destination.
 * @return Empty panel name for settings home, or null for an unsupported page.
 */
const char* SettingsPanel(SettingsPage page) {
    switch (page) {
    case SettingsPage::HOME:      return "";
    case SettingsPage::ABOUT:     return "about";
    case SettingsPage::DISPLAY:   return "display";
    case SettingsPage::SOUND:     return "sound";
    case SettingsPage::WIFI:      return "wifi";
    case SettingsPage::BLUETOOTH: return "bluetooth";
    case SettingsPage::APPS:      return "applications";
    case SettingsPage::DATE_TIME: return "datetime";
    case SettingsPage::BATTERY:   return "power";
    default:                      return nullptr;
    }
}

/**
 * @brief Selects the settings executable and arguments for the current desktop.
 * @param page Native settings page requested by the caller.
 * @return The selected local executable and its arguments, or an empty command.
 */
SettingsCommand SettingsFor(SettingsPage page) {
    const auto* panel = SettingsPanel(page);
    if (!panel) {
        return {};
    }
    std::string desktop(Environment("XDG_CURRENT_DESKTOP"));
    std::transform(desktop.begin(), desktop.end(), desktop.begin(), [](unsigned char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : static_cast<char>(c);
    });
    if (desktop.find("gnome") != std::string::npos || desktop == "ubuntu" || desktop.empty()) {
        if (const auto command = FindCommand("gnome-control-center"); !command.empty()) {
            return *panel ? SettingsCommand{command, {panel}} : SettingsCommand{command, {}};
        }
    }
    if (page == SettingsPage::HOME) {
        for (const auto* name : {"systemsettings", "xfce4-settings-manager", "cinnamon-settings"}) {
            if (const auto command = FindCommand(name); !command.empty()) {
                return {command, {}};
            }
        }
    }
    return {};
}

/**
 * @brief Pairs a portable action with the corresponding logind capability and action calls.
 * @param action System action requested by the caller.
 * @return The names of the corresponding logind capability and action methods.
 */
PowerMethod PowerFor(PowerAction action) {
    switch (action) {
    case PowerAction::SHUTDOWN: return {"CanPowerOff", "PowerOff"};
    case PowerAction::RESTART:  return {"CanReboot", "Reboot"};
    case PowerAction::SLEEP:    return {"CanSuspend", "Suspend"};
    default:                    return {nullptr, nullptr};
    }
}

/**
 * @brief Starts a machine-readable local helper with isolated input and owned output.
 * @param helper Path to the local executable implementing the operation.
 * @param args Arguments passed directly to the native helper.
 * @param mergeDiagnostics Whether standard error belongs in the collected output.
 * @param input Clipboard input descriptor, or -1 to keep normal captured-helper behavior.
 * @return Nonblocking read descriptor and child on success, or the first setup error.
 */
Result<LinuxCommandStream> StartCapturedCommand(
    const Path&                     helper,
    const std::vector<std::string>& args,
    bool                            mergeDiagnostics,
    int                             input = -1) {
    if (helper.empty()) {
        return Unavailable("The system helper is unavailable");
    }
    int pipeFds[2];
    if (pipe2(pipeFds, O_CLOEXEC) == -1) {
        return FileError({errno, std::generic_category()});
    }
    XOS::Common::ScopeExit       closeRead([&]() noexcept { close(pipeFds[0]); });
    const XOS::Common::ScopeExit closeWrite([&]() noexcept { close(pipeFds[1]); });

    // A service may have closed its own standard streams. Keep pipe ends out of remapped slots.
    for (auto& fd : pipeFds) {
        if (fd <= STDERR_FILENO) {
            const int copy = fcntl(fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            if (copy == -1) {
                return FileError({errno, std::generic_category()});
            }
            close(fd);
            fd = copy;
        }
    }
    const int flags = fcntl(pipeFds[0], F_GETFL);
    if (flags == -1 || fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK) == -1) {
        return FileError({errno, std::generic_category()});
    }
    posix_spawn_file_actions_t actions;
    int                        error = posix_spawn_file_actions_init(&actions);
    if (error) {
        return FileError({error, std::generic_category()});
    }
    const XOS::Common::ScopeExit destroy([&]() noexcept { posix_spawn_file_actions_destroy(&actions); });
    error = input == -1
                ? posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0)
                : posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO);
    if (!error) {
        // Clipboard selection owners can outlive the publishing process. Do not lend them a pipe.
        error = input == -1 ? posix_spawn_file_actions_adddup2(&actions, pipeFds[1], STDOUT_FILENO)
                            : posix_spawn_file_actions_addopen(
                                  &actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    }
    if (!error) {
        error = mergeDiagnostics
                    ? posix_spawn_file_actions_adddup2(&actions, pipeFds[1], STDERR_FILENO)
                    : posix_spawn_file_actions_addopen(
                          &actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    }
    if (error) {
        return FileError({error, std::generic_category()});
    }
    posix_spawnattr_t attributes;
    error = posix_spawnattr_init(&attributes);
    if (error) {
        return FileError({error, std::generic_category()});
    }
    const XOS::Common::ScopeExit destroyAttributes(
        [&]() noexcept { posix_spawnattr_destroy(&attributes); });
    // The captured helper owns its process group, so timeout cleanup can stop inherited output.
    error = posix_spawnattr_setpgroup(&attributes, 0);
    if (!error) {
        error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    }
    if (error) {
        return FileError({error, std::generic_category()});
    }
    const auto result = Spawn(helper, args, &actions, true, &attributes);
    if (const auto* failure = std::get_if<Error>(&result)) {
        return *failure;
    }
    closeRead.Release();
    return LinuxCommandStream{pipeFds[0], std::get<pid_t>(result)};
}

/**
 * @brief Runs a helper with one deadline for output collection and process exit.
 * @param helper Path to the local executable implementing the operation.
 * @param args Arguments passed directly to the native helper.
 * @param timeout Maximum time collecting output and waiting for exit.
 * @param mergeDiagnostics Whether standard error should be appended to the returned output.
 * @return Captured helper output or the error explaining its failure.
 */
Result<std::string> CaptureCommand(
    const Path&                     helper,
    const std::vector<std::string>& args,
    std::chrono::milliseconds       timeout,
    bool                            mergeDiagnostics = true) {
    const auto command = StartCapturedCommand(helper, args, mergeDiagnostics);
    if (const auto* error = std::get_if<Error>(&command)) {
        return *error;
    }
    const auto stream = std::get<LinuxCommandStream>(command);
    return CollectLinuxCommandOutput(stream.fd_, stream.child_, timeout, mergeDiagnostics);
}

/**
 * @brief Executes a bounded system-bus request through busctl.
 * @param args Arguments passed directly to the native helper.
 * @param timeout Outer deadline, with room for busctl to report its own timeout.
 * @return Output from the system-bus helper or a portable error.
 */
Result<std::string> CallBus(
    const std::vector<std::string>& args,
    std::chrono::milliseconds       timeout = std::chrono::seconds(6)) {
    return RunLinuxCommand("busctl", args, timeout);
}

/**
 * @brief Queries or invokes logind, allowing interactive authorization for an action.
 * @param method Native method selected for the requested operation.
 * @param request Whether to invoke the system action instead of probing it.
 * @return Serialized logind result or a portable error.
 */
Result<std::string> CallLogind(const PowerMethod& method, bool request) {
    std::vector<std::string> args{
        "--system",
        "--no-pager",
        request ? "--timeout=60s" : "--timeout=3s",
        request ? "--allow-interactive-authorization=yes" : "--allow-interactive-authorization=no",
        "call",
        "org.freedesktop.login1",
        "/org/freedesktop/login1",
        "org.freedesktop.login1.Manager",
        request ? method.action_ : method.query_};
    if (request) {
        args.insert(args.end(), {"b", "true"});
    }

    return CallBus(args, std::chrono::seconds(request ? 62 : 4));
}

/**
 * @brief Converts successful helper output into an action result without retaining text.
 * @param result Completed operation result passed to the consumer.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult BusAction(Result<std::string> result) {
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    return std::monostate{};
}

/**
 * @brief Encodes a filesystem path as a file URI for a desktop handler.
 * @param path Local filesystem path for this operation.
 * @return An encoded local file URI.
 */
std::string FileUri(const Path& path) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string    uri   = "file://";
    for (const unsigned char c : path.native()) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '-' || c == '_' || c == '.' || c == '~') {
            uri += static_cast<char>(c);
        } else {
            uri += '%';
            uri += hex[c >> 4];
            uri += hex[c & 15];
        }
    }
    return uri;
}

/**
 * @brief Decodes a named assignment in the operating-system release file.
 * @param line Text record produced by the provider.
 * @param key Platform key, identifier, or property to resolve.
 * @return Decoded value for the matching operating-system release key.
 */
std::string OsReleaseValue(const std::string& line, std::string_view key) {
    if (!line.starts_with(key)) {
        return {};
    }
    auto value = line.substr(key.size());
    if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
        value.front() == value.back()) {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

/**
 * @brief Finds a processor model label in the operating-system CPU information.
 * @return The model label when one can be read.
 */
std::optional<std::string> CpuModel() {
    std::ifstream cpu_info("/proc/cpuinfo");
    std::string   line;
    while (std::getline(cpu_info, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const auto end_key = line.find_last_not_of(" \t", colon - 1);
        const auto key     = line.substr(0, end_key + 1);
        if (key == "model name" || key == "Hardware") {
            const auto value = line.find_first_not_of(" \t", colon + 1);
            if (value != std::string::npos) {
                return line.substr(value);
            }
        }
    }
    return std::nullopt;
}

/**
 * @brief Parses this application's Desktop Entry group with whitespace around assignments.
 * @param body Contents read from the registered login entry.
 * @return Disabled or registered state for the current user entry.
 */
StartupState ReadStartupEntry(std::string_view body) {
    bool desktopEntry = false;
    bool executable   = false;
    while (!body.empty()) {
        const auto newline = body.find('\n');
        const auto line    = XOS::Common::TrimAsciiWhitespace(body.substr(0, newline));
        body.remove_prefix(newline == std::string_view::npos ? body.size() : newline + 1);
        if (line.starts_with('[')) {
            if (desktopEntry) {
                break;
            }
            desktopEntry = line == "[Desktop Entry]";
        } else if (desktopEntry && !line.starts_with('#')) {
            const auto equals = line.find('=');
            if (equals == std::string_view::npos) {
                continue;
            }
            const auto key   = XOS::Common::TrimAsciiWhitespace(line.substr(0, equals));
            const auto value = XOS::Common::TrimAsciiWhitespace(line.substr(equals + 1));
            if ((key == "Hidden" && value == "true") ||
                (key == "X-GNOME-Autostart-enabled" && value == "false")) {
                return StartupState::DISABLED;
            }
            executable |= key == "Exec" && !value.empty();
        }
    }
    return executable ? StartupState::REGISTERED : StartupState::DISABLED;
}

/**
 * @brief Inspects a size-bounded autostart file and distinguishes absence from a disabled entry.
 * @param path Eligible user or system autostart entry.
 * @return The optional registration state or an error reading a present entry.
 */
Result<std::optional<StartupState>> StartupEntryState(const Path& path) {
    constexpr std::size_t kMaxEntrySize = 64 * 1024;
    const auto            contents      = XOS::Common::ReadFile(path, kMaxEntrySize);
    if (!contents) {
        const auto& error = contents.GetError();
        if (error == std::errc::no_such_file_or_directory) {
            return std::optional<StartupState>{};
        }
        if (error == std::errc::invalid_argument || error == std::errc::is_a_directory) {
            return Error{ErrorCode::CONFLICT, "The login entry is not an ordinary file"};
        }
        return FileError(error);
    }
    const auto& bytes = contents.GetValue();
    if (bytes.empty()) {
        return std::optional(StartupState::DISABLED);
    }
    const std::string_view body(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (body.find('\0') != std::string_view::npos) {
        return Error{ErrorCode::SYSTEM_ERROR, "The login entry contains invalid text"};
    }
    return std::optional(ReadStartupEntry(body));
}

/**
 * @brief Applies the desktop's configured search order to system-wide autostart records.
 * @param name Filename shared by user and system login entries for the same application.
 * @return State of the first system entry, disabled when none exists, or a filesystem error.
 */
Result<StartupState> SystemStartupState(const Path& name) {
    auto search = Environment("XDG_CONFIG_DIRS");
    if (search.empty()) {
        search = "/etc/xdg";
    }
    while (!search.empty()) {
        const auto separator = search.find(':');
        const Path directory(search.substr(0, separator));
        // XDG ignores relative directory entries. The first existing file has precedence.
        if (directory.is_absolute()) {
            auto state = StartupEntryState(directory / "autostart" / name);
            if (auto* error = std::get_if<Error>(&state)) {
                return std::move(*error);
            }
            if (const auto& entry = std::get<std::optional<StartupState>>(state)) {
                return *entry;
            }
        }
        if (separator == std::string_view::npos) {
            break;
        }
        search.remove_prefix(separator + 1);
    }
    return StartupState::DISABLED;
}

/**
 * @brief Publishes a complete startup entry atomically using an adjacent temporary file.
 * @param target Destination path for the user’s autostart entry.
 * @param body Serialized content to write or submit.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult WriteStartupFile(const Path& target, std::string_view body) {
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    if (error) {
        return FileError(error);
    }
    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(body.data()), body.size());
    const auto saved = XOS::Common::WriteFileAtomically(target, bytes);
    return saved ? ActionResult(std::monostate{}) : ActionResult(FileError(saved.GetError()));
}

class LinuxBackend final : public Backend {
public:

    /**
     * @brief Stores the application configuration used by Linux operations.
     * @param options Configuration stored by the backend.
     */
    explicit LinuxBackend(BackendOptions options) : options_(std::move(options)) {
    }

    /**
     * @brief Identifies this implementation’s operating-system target.
     * @return Operating-system identifier for the selected adapter.
     */
    OperatingSystem System() const noexcept override {
        return OperatingSystem::LINUX;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param capability Operation or permission to query.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO: return Availability::AVAILABLE;
        case Capability::MEMORY_INFO:
            return std::holds_alternative<MemoryInfo>(GetMemoryInfo()) ? Availability::AVAILABLE
                                                                       : Availability::UNAVAILABLE;
        case Capability::REVEAL_PATH:
            return HasDesktop() && !FindCommand("busctl").empty() ? Availability::AVAILABLE
                                                                  : Availability::UNAVAILABLE;
        case Capability::OPEN_PATH:
        case Capability::OPEN_WEB_PAGE:
            return HasDesktop() && !FindCommand("xdg-open").empty() ? Availability::AVAILABLE
                                                                    : Availability::UNAVAILABLE;
        case Capability::LOGIN_STARTUP:
            return StartupFile().empty() ? Availability::UNAVAILABLE : Availability::AVAILABLE;
        default: return Backend::Query(capability);
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param page Native settings page requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(SettingsPage page) const override {
        if (!SettingsPanel(page)) {
            return Availability::UNSUPPORTED;
        }
        return HasDesktop() && !SettingsFor(page).executable_.empty() ? Availability::AVAILABLE
                                                                      : Availability::UNAVAILABLE;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param action System action requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(PowerAction action) const override {
        if (action == PowerAction::LOCK) {
            return HasDesktop() && !Environment("XDG_SESSION_ID").empty() &&
                           !FindCommand("busctl").empty()
                       ? Availability::AVAILABLE
                       : Availability::UNAVAILABLE;
        }
        if (action == PowerAction::LOG_OUT) {
            return HasDesktop() && !FindCommand("gnome-session-quit").empty()
                       ? Availability::AVAILABLE
                       : Availability::UNAVAILABLE;
        }
        const auto method = PowerFor(action);
        if (!method.query_) {
            return Availability::UNSUPPORTED;
        }
        const auto result = CallLogind(method, false);
        if (const auto* reply = std::get_if<std::string>(&result)) {
            const auto value = XOS::Common::TrimAsciiWhitespace(*reply);
            if (value == "s \"yes\"") {
                return Availability::AVAILABLE;
            }
            if (value == "s \"challenge\"") {
                return Availability::AUTHORIZATION_REQUIRED;
            }
            if (value == "s \"na\"") {
                return Availability::UNSUPPORTED;
            }
        }
        return Availability::UNAVAILABLE;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param match Strategy used to compare process identifiers.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(ProcessMatch match) const override {
        if (match != ProcessMatch::PROCESS_NAME && match != ProcessMatch::EXECUTABLE_PATH) {
            return Availability::UNSUPPORTED;
        }
        return access("/proc/self/status", R_OK) == 0 ? Availability::AVAILABLE
                                                      : Availability::UNAVAILABLE;
    }

    /**
     * @brief Resolves the requested directory using the target’s filesystem conventions.
     * @param directory Directory kind or location to inspect.
     * @return The resolved absolute filesystem path or an error.
     */
    Result<Path> GetDirectory(Directory directory) const override {
        if (directory == Directory::TEMPORARY) {
            return Backend::GetDirectory(directory);
        }
        return ResolvePosixDirectory(directory, options_.application_id_);
    }

    /**
     * @brief Reads the operating-system and processor snapshot from the target.
     * @return System information or an error obtaining it.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        struct utsname kernel{};
        if (uname(&kernel) < 0) {
            return FileError({errno, std::generic_category()});
        }
        std::ifstream release("/etc/os-release");
        if (!release) {
            release.open("/usr/lib/os-release");
        }
        std::string name, version, line;
        while (std::getline(release, line)) {
            if (line.starts_with("NAME=")) {
                name = OsReleaseValue(line, "NAME=");
            } else if (line.starts_with("VERSION_ID=")) {
                version = OsReleaseValue(line, "VERSION_ID=");
            }
        }
        SystemInfo info{
            name.empty() ? "Linux" : std::move(name),
            version.empty() ? kernel.release : std::move(version),
            kernel.machine,
            CpuModel(),
            std::thread::hardware_concurrency(),
            std::nullopt};
        double seconds;
        if (std::ifstream("/proc/uptime") >> seconds && seconds >= 0) {
            info.uptime_ = std::chrono::seconds(static_cast<std::int64_t>(seconds));
        }
        return info;
    }

    /**
     * @brief Reports the physical memory information available on this target.
     * @return Physical memory information or an error obtaining it.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        return ProcMemoryInfo();
    }

    /**
     * @brief Dispatches a supported settings destination through the native desktop or app.
     * @param page Native settings page requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenSettings(SettingsPage page) const override {
        const auto availability = Query(page);
        if (availability == Availability::UNSUPPORTED) {
            return Unsupported();
        }
        if (availability != Availability::AVAILABLE) {
            return Unavailable("The settings page is unavailable in this desktop session");
        }
        auto command = SettingsFor(page);
        return Launch(command.executable_, command.arguments_);
    }

    /**
     * @brief Dispatches the validated power action through the native session.
     * @param action System action requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult RequestPowerAction(PowerAction action) const override {
        if (action == PowerAction::LOCK) {
            if (Query(action) != Availability::AVAILABLE) {
                return Unavailable("The active desktop session is unavailable");
            }
            return BusAction(CallBus(
                {"--system",
                 "--timeout=3s",
                 "call",
                 "org.freedesktop.login1",
                 "/org/freedesktop/login1",
                 "org.freedesktop.login1.Manager",
                 "LockSession",
                 "s",
                 std::string(Environment("XDG_SESSION_ID"))}));
        }
        if (action == PowerAction::LOG_OUT) {
            if (Query(action) != Availability::AVAILABLE) {
                return Unavailable("The desktop session has no supported logout helper");
            }
            return Launch(FindCommand("gnome-session-quit"), {"--logout"});
        }
        const auto method = PowerFor(action);
        return method.action_ ? BusAction(CallLogind(method, true)) : ActionResult(Unsupported());
    }

    /**
     * @brief Inspects the application’s current-user login registration.
     * @return Current registration state or an error reading it.
     */
    Result<StartupState> GetLoginStartup() const override {
        const auto file = StartupFile();
        if (file.empty()) {
            return Unavailable("A valid application ID and XDG config directory are required");
        }
        auto state = StartupEntryState(file);
        if (auto* error = std::get_if<Error>(&state)) {
            return std::move(*error);
        }
        if (const auto& personal = std::get<std::optional<StartupState>>(state)) {
            return *personal;
        }
        return SystemStartupState(file.filename());
    }

    /**
     * @brief Updates or removes the application’s current-user login registration.
     * @param enabled Whether the requested setting should be enabled.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult SetLoginStartup(bool enabled) const override {
        const auto target = StartupFile();
        if (target.empty()) {
            return Unavailable("A valid application ID and XDG config directory are required");
        }
        std::error_code error;
        if (!enabled) {
            auto inherited = SystemStartupState(target.filename());
            if (auto* failure = std::get_if<Error>(&inherited)) {
                return std::move(*failure);
            }
            if (std::get<StartupState>(inherited) == StartupState::REGISTERED) {
                // Deleting a user entry would expose the system entry. Hide it for this user.
                return WriteStartupFile(
                    target,
                    "[Desktop Entry]\nType=Application\nName=" + options_.application_id_ +
                        "\nHidden=true\n");
            }
            // Unlink only the entry itself. A directory at this path belongs to the user.
            if (unlink(target.c_str()) == 0 || errno == ENOENT) {
                return std::monostate{};
            }
            return FileError({errno, std::generic_category()});
        }
        auto executable = options_.startup_executable_;
        if (executable.empty()) {
            executable = std::filesystem::read_symlink("/proc/self/exe", error);
            if (error) {
                return FileError(error);
            }
        }
        if (!executable.is_absolute() ||
            std::any_of(
                executable.native().begin(), executable.native().end(), [](unsigned char c) {
                    return c < 32 || c == 127 || c == '=';
                })) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "A valid absolute startup executable is required"};
        }
        if (!std::filesystem::is_regular_file(executable, error)) {
            return error ? FileError(error) : Unavailable("The login executable is not available");
        }
        if (access(executable.c_str(), X_OK) != 0) {
            return FileError({errno, std::generic_category()});
        }
        return WriteStartupFile(
            target,
            "[Desktop Entry]\nType=Application\nName=" + options_.application_id_ +
                "\nExec=" + DesktopExec(executable) + "\n");
    }

private:

    /**
     * @brief Resolves the XDG autostart entry for the configured application ID.
     * @return Path of the XDG startup entry, or an empty path when it cannot be resolved.
     */
    Path StartupFile() const {
        const auto config = PosixDirectoryBase("XDG_CONFIG_HOME", ".config");
        if (config.empty() || !ValidApplicationId(options_.application_id_)) {
            return {};
        }
        return config / "autostart" / (options_.application_id_ + ".platform.desktop");
    }

    /**
     * @brief Submits a validated URL through the target’s native open mechanism.
     * @param url Validated destination URL supplied by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenWebPageImpl(std::string_view url) const override {
        if (!HasDesktop()) {
            return Unavailable("No desktop session is available");
        }
        return Launch(FindCommand("xdg-open"), {std::string(url)});
    }

    /**
     * @brief Opens or reveals the validated path through the system file handler.
     * @param path Local filesystem path for this operation.
     * @param reveal Whether to select the path in the file manager.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenPathImpl(const Path& path, bool reveal) const override {
        if (!HasDesktop()) {
            return Unavailable("No desktop session is available");
        }
        if (!reveal) {
            return Launch(FindCommand("xdg-open"), {path.native()});
        }
        return BusAction(CallBus(
            {"--user",
             "--timeout=5s",
             "call",
             "org.freedesktop.FileManager1",
             "/org/freedesktop/FileManager1",
             "org.freedesktop.FileManager1",
             "ShowItems",
             "ass",
             "1",
             FileUri(path),
             ""}));
    }

    /**
     * @brief Enumerates native process records and compares the requested exact identifier.
     * @param match Strategy used to compare process identifiers.
     * @return The reported process state or an error querying it.
     * @param value Validated exact identifier, absolute path, or process name.
     */
    Result<RunningState> FindProcessImpl(ProcessMatch match, std::string_view value)
        const override {
        if (match != ProcessMatch::PROCESS_NAME && match != ProcessMatch::EXECUTABLE_PATH) {
            return Unsupported();
        }
        const bool by_path = match == ProcessMatch::EXECUTABLE_PATH;
        if (by_path && !Path(value).is_absolute()) {
            return Error{ErrorCode::INVALID_ARGUMENT, "An absolute executable path is required"};
        }
        std::error_code error;
        auto expected = by_path ? std::filesystem::weakly_canonical(value, error) : Path{};
        if (by_path && error) {
            expected = Path(value);
        }
        error.clear();
        std::filesystem::directory_iterator processes("/proc", error), end;
        bool                                incomplete = false;
        while (!error && processes != end) {
            const auto& process = processes->path();
            if (process.filename().native().find_first_not_of("0123456789") == std::string::npos) {
                if (by_path) {
                    std::error_code link_error;
                    const auto      executable =
                        std::filesystem::read_symlink(process / "exe", link_error);
                    if (!link_error && (executable.native() == value || executable == expected)) {
                        return RunningState::RUNNING;
                    }
                    incomplete |= link_error == std::errc::permission_denied ||
                                  link_error == std::errc::operation_not_permitted;
                } else {
                    errno = 0;
                    std::ifstream file(process / "comm");
                    const int     open_error = errno;
                    std::string   name;
                    // comm can contain embedded newlines. procfs appends a single newline.
                    name.assign(std::istreambuf_iterator<char>(file), {});
                    if (!name.empty() && name.back() == '\n') {
                        name.pop_back();
                    }
                    if (name == value) {
                        return RunningState::RUNNING;
                    }
                    incomplete |= open_error == EACCES || open_error == EPERM;
                }
            }
            processes.increment(error);
        }
        return error || incomplete ? RunningState::UNKNOWN : RunningState::NOT_RUNNING;
    }

    BackendOptions options_;
};

}  // namespace

/**
 * @brief Captures bounded output from a local executable without using a shell.
 * @param name Executable name used to search absolute PATH entries.
 * @param arguments Arguments passed to the helper without shell interpretation.
 * @param timeout Maximum execution and output collection time after spawn.
 * @return The complete output on success, or a system helper error.
 */
Result<std::string> Internal::RunLinuxCommand(
    std::string_view                name,
    const std::vector<std::string>& arguments,
    std::chrono::milliseconds       timeout) {
    if (timeout <= std::chrono::milliseconds::zero()) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A positive system-helper timeout is required"};
    }
    return CaptureCommand(FindCommand(name), arguments, timeout);
}

/**
 * @brief Starts a local helper whose output remains readable as events arrive.
 * @param name Local executable name.
 * @param arguments Arguments passed directly to the executable.
 * @return Owned pipe descriptor and child process ID, or an error.
 */
Result<Internal::LinuxCommandStream> Internal::StartLinuxCommandStream(
    std::string_view                name,
    const std::vector<std::string>& arguments) {
    return StartCapturedCommand(FindCommand(name), arguments, false);
}

/**
 * @brief Stops a captured helper group and reaps its original child.
 * @param child Unreaped captured helper PID and group leader, or a negative sentinel.
 */
void Internal::StopLinuxCommandStream(pid_t child) {
    if (child <= 1) {
        return;
    }
    // Keep the group leader's PID reserved even if it exited before one of its descendants.
    siginfo_t observation{};
    int       result;
    do {
        result = waitid(P_PID, static_cast<id_t>(child), &observation, WEXITED | WNOHANG | WNOWAIT);
    } while (result < 0 && errno == EINTR);
    if (result == 0) {
        kill(-child, SIGKILL);
        if (observation.si_pid == 0) {
            // Also stop the child itself if it changed its process group after startup.
            kill(child, SIGKILL);
        }
        WaitForChild(child);
    }
}

/**
 * @brief Checks whether a local helper is executable on the configured PATH.
 * @param name Name of the object looked up by the operation.
 * @return True when a usable executable was located.
 */
bool Internal::HasLinuxCommand(std::string_view name) {
    return !FindCommand(name).empty();
}

/**
 * @brief Captures clipboard bytes without interleaving the helper's standard error.
 * @param name Executable to locate on the configured PATH.
 * @param arguments Arguments passed directly to the native helper.
 * @param timeout Shared budget for the selection transfer and helper exit.
 * @return Exact standard output or a portable failure.
 */
Result<std::string> Internal::RunLinuxClipboardReader(
    std::string_view                name,
    const std::vector<std::string>& arguments,
    std::chrono::milliseconds       timeout) {
    return CaptureCommand(FindCommand(name), arguments, timeout, false);
}

/**
 * @brief Supplies clipboard data through a temporary anonymous file instead of command arguments.
 * @param name Clipboard helper executable to resolve.
 * @param arguments Native arguments passed without a shell.
 * @param text Clipboard text to deliver through standard input.
 * @return Success when the publishing process reports that it accepted the selection.
 */
ActionResult Internal::RunLinuxClipboardWriter(
    std::string_view                name,
    const std::vector<std::string>& arguments,
    std::string_view                text) {
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::tmpfile(), std::fclose);
    if (!file ||
        (!text.empty() && std::fwrite(text.data(), 1, text.size(), file.get()) != text.size()) ||
        std::fflush(file.get()) != 0 || std::fseek(file.get(), 0, SEEK_SET) != 0) {
        return Unavailable("Could not prepare private input for the Linux clipboard helper");
    }
    const int input = fcntl(fileno(file.get()), F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    if (input == -1) {
        return FileError({errno, std::generic_category()});
    }
    file.reset();
    const XOS::Common::ScopeExit closeInput([&]() noexcept { close(input); });
    const auto started = StartCapturedCommand(FindCommand(name), arguments, false, input);
    if (const auto* error = std::get_if<Error>(&started)) {
        return *error;
    }
    const auto stream = std::get<LinuxCommandStream>(started);
    auto result = CollectLinuxCommandOutput(stream.fd_, stream.child_, std::chrono::seconds(3));
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    return std::monostate{};
}

/**
 * @brief Creates an independent adapter for the current operating system.
 * @param options Application identity and startup configuration.
 * @return The caller-owned backend.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions options) {
    return std::make_unique<LinuxBackend>(std::move(options));
}

}  // namespace XOS::Platform
