/**
 * @file backend.cc
 * @brief Implements system backend defaults and validates portable inputs.
 */

#include "backend-internal.h"
#include "desktop-internal.h"
#include "desktop-shortcut-internal.h"
#include "environment-native.h"
#include "file-open-native.h"
#include "process-native.h"
#include "common/files/util.h"
#include "common/strings/ascii.h"

#include <algorithm>
#include <charconv>

#if defined(__wasi__) || defined(__EMSCRIPTEN__)
#include <cerrno>
#include <cstdlib>
#include <sys/stat.h>
#endif

namespace XOS::Platform {
namespace {

/**
 * @brief Rejects control bytes before dispatching text to an operating system handler.
 * @return True when the text contains a control byte.
 * @param value Text to scan for disallowed control bytes.
 */
bool HasControl(std::string_view value) {
    return std::any_of(value.begin(), value.end(), XOS::Common::IsAsciiControl);
}

/**
 * @brief Checks the optional port in an HTTP authority.
 * @param port Port text after the colon, or empty for the default port.
 * @return True if the optional port is numeric and within the valid range.
 */
bool ValidPort(std::string_view port) {
    if (port.empty()) {
        return true;
    }
    unsigned   number = 0;
    const auto end    = port.data() + port.size();
    const auto parsed = std::from_chars(port.data(), end, number);
    return parsed.ec == std::errc{} && parsed.ptr == end && number <= 65535;
}

/**
 * @brief Checks for a nonempty host and a valid authority shape before desktop dispatch.
 * @param authority Optional user information followed by the host and port.
 * @return True for a nonempty host with correctly placed brackets and port delimiters.
 */
bool ValidWebAuthority(std::string_view authority) {
    if (const auto separator = authority.find('@'); separator != std::string_view::npos) {
        authority.remove_prefix(separator + 1);
    }
    if (authority.empty() || authority.find('@') != std::string_view::npos) {
        return false;
    }
    if (authority.starts_with('[')) {
        const auto close = authority.find(']');
        if (close == std::string_view::npos || close == 1 ||
            authority.substr(1, close - 1).find('[') != std::string_view::npos) {
            return false;
        }
        const auto suffix = authority.substr(close + 1);
        return suffix.empty() || (suffix.starts_with(':') && ValidPort(suffix.substr(1)));
    }
    const auto colon = authority.find(':');
    return colon != 0 && authority.find_first_of("[]") == std::string_view::npos &&
           (colon == std::string_view::npos || ValidPort(authority.substr(colon + 1)));
}

#if !defined(__wasi__)
/**
 * @brief Resolves a validated path and checks that it is suitable for dispatch.
 * @param path Filesystem path that passed native-text validation.
 * @param regularOnly Whether to reject directories and special files.
 * @return An existing absolute path or an input or filesystem error.
 */
Result<std::filesystem::path> ResolveLaunchPath(
    const std::filesystem::path& path,
    bool                         regularOnly) {
    std::error_code error;
    auto            absolute = std::filesystem::absolute(path, error);
    if (error) {
        return Internal::FileError(error);
    }
    const auto status = std::filesystem::status(absolute, error);
    if (status.type() == std::filesystem::file_type::not_found) {
        return Internal::Unavailable("The path does not exist");
    }
    if (error) {
        return Internal::FileError(error);
    }
    if (regularOnly && !std::filesystem::is_regular_file(status)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "The path must identify a regular file"};
    }
    return absolute;
}
#endif

}  // namespace

/**
 * @brief Maps filesystem errors to the portable backend error categories.
 * @param code Error or result code reported by the native provider.
 * @return A portable error with the relevant category and diagnostic.
 */
Error Internal::FileError(const std::error_code& code) {
    if (code == std::errc::permission_denied || code == std::errc::operation_not_permitted ||
        code == std::errc::read_only_file_system) {
        return {ErrorCode::PERMISSION_DENIED, code.message()};
    }
    if (code == std::errc::function_not_supported || code == std::errc::not_supported ||
        code == std::errc::operation_not_supported) {
        return {ErrorCode::UNSUPPORTED, code.message()};
    }
    if (code == std::errc::no_such_file_or_directory || code == std::errc::not_a_directory ||
        code == std::errc::no_such_process) {
        return {ErrorCode::UNAVAILABLE, code.message()};
    }
    if (code == std::errc::file_exists) {
        return {ErrorCode::CONFLICT, code.message()};
    }
    if (code == std::errc::not_enough_memory || code == std::errc::no_space_on_device ||
        code == std::errc::too_many_files_open ||
        code == std::errc::too_many_files_open_in_system) {
        return {ErrorCode::RESOURCE_EXHAUSTED, code.message()};
    }
    return {ErrorCode::SYSTEM_ERROR, code.message()};
}

#if defined(__wasi__) || defined(__EMSCRIPTEN__)
/**
 * @brief Checks the path through the guest filesystem before returning it to the caller.
 * @param path Configured operation path in the guest filesystem.
 * @return The visible absolute directory or its access or availability error.
 */
Result<std::filesystem::path> Internal::CheckGuestDirectory(std::filesystem::path path) {
    if (!Internal::IsAbsolutePath(path)) {
        return Internal::Unavailable("An absolute guest directory path is required");
    }
    struct stat info{};
    if (stat(path.c_str(), &info) != 0) {
        const auto code = errno;
#ifdef ENOTCAPABLE
        if (code == ENOTCAPABLE) {
            return Error{
                ErrorCode::PERMISSION_DENIED, "The WASI host did not expose the directory"};
        }
#endif
        return Internal::FileError({code, std::generic_category()});
    }
    if (!S_ISDIR(info.st_mode)) {
        return Internal::Unavailable("The guest path is not a directory");
    }
    return path;
}
#endif

/**
 * @brief Reports the system identity when a target supplies only the generic defaults.
 * @return The unknown operating-system sentinel.
 */
OperatingSystem Backend::System() const noexcept {
    return OperatingSystem::UNKNOWN;
}

/**
 * @brief Checks a general system operation in the current session.
 * @param capability Operation to check.
 * @return Current availability of the operation.
 */
Availability Backend::Query(Capability capability) const {
    switch (capability) {
#if !defined(__wasi__)
    case Capability::STORAGE_INFO: return Availability::AVAILABLE;
#endif
    case Capability::ENVIRONMENT_VARIABLES: return Internal::kEnvironmentAvailability;
    case Capability::GLOBAL_SHORTCUT:       return Internal::QueryNativeGlobalShortcut();
    case Capability::GLOBAL_INPUT:          return Internal::QueryNativeGlobalInput();
#if defined(NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS)
    case Capability::OPEN_FILE_WITH_APPLICATION:
        return Internal::QueryNativeFileOpen(FileOpenMode::SPECIFIC_APPLICATION);
    case Capability::CHOOSE_FILE_APPLICATION:
        return Internal::QueryNativeFileOpen(FileOpenMode::CHOOSE_APPLICATION);
#endif
#if defined(NXR_PLATFORM_HAS_DESKTOP_SHORTCUT)
    case Capability::DESKTOP_SHORTCUT: return Internal::QueryNativeDesktopShortcut(*this);
    case Capability::DESKTOP_SHORTCUT_QUERY:
        return Internal::QueryNativeDesktopShortcutPresence(*this);
#endif
#if defined(NXR_PLATFORM_HAS_STORAGE_VOLUMES)
    case Capability::STORAGE_VOLUMES: return Availability::AVAILABLE;
#endif
    case Capability::SYSTEM_TRAY: return Internal::QueryNativeTray();
#if defined(NXR_PLATFORM_HAS_PROCESS_LIST)
    case Capability::PROCESS_LIST: return Internal::NativeProcessAvailability();
#endif
#if defined(NXR_PLATFORM_HAS_SINGLE_INSTANCE)
    case Capability::SINGLE_INSTANCE: return Query(Directory::DATA);
#endif
#if defined(NXR_PLATFORM_HAS_FILE_WATCH)
    case Capability::FILE_WATCH: return Availability::AVAILABLE;
#endif
    default: return Availability::UNSUPPORTED;
    }
}

/**
 * @brief Checks whether the requested system directory is accessible.
 * @param directory Directory kind to check.
 * @return Current directory availability.
 */
Availability Backend::Query(Directory directory) const {
    if (!Internal::KnownDirectory(directory)) {
        return Availability::UNSUPPORTED;
    }
    const auto  resolved = GetDirectory(directory);
    const auto* error    = std::get_if<Error>(&resolved);
    return error ? Internal::ErrorAvailability(*error) : Availability::AVAILABLE;
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
Availability Backend::Query(SettingsPage) const {
    return Availability::UNSUPPORTED;
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
Availability Backend::Query(PowerAction) const {
    return Availability::UNSUPPORTED;
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
Availability Backend::Query(ProcessMatch) const {
    return Availability::UNSUPPORTED;
}

/**
 * @brief Resolves a system or application directory.
 * @param directory Directory kind to resolve.
 * @return Absolute path or an error if the location cannot be resolved.
 */
Result<std::filesystem::path> Backend::GetDirectory(Directory directory) const {
    if (directory != Directory::TEMPORARY) {
        return Internal::Unsupported();
    }
#if defined(__wasi__)
    const char* configured = std::getenv("TMPDIR");
    return Internal::CheckGuestDirectory(configured && *configured ? configured : "/tmp");
#else
    std::error_code error;
    auto            path = std::filesystem::temp_directory_path(error);
    if (error) {
        return Internal::FileError(error);
    }
    if (path.is_relative()) {
        path = std::filesystem::absolute(path, error);
        if (error) {
            return Internal::FileError(error);
        }
    }
    return path;
#endif
}

/**
 * @brief Reads information about the operating system and processor.
 * @return The system snapshot or an error if the provider is unavailable.
 */
Result<SystemInfo> Backend::GetSystemInfo() const {
    return Internal::Unsupported();
}

/**
 * @brief Reads system-wide physical memory information.
 * @return The memory snapshot or an error if the provider is unavailable.
 */
Result<MemoryInfo> Backend::GetMemoryInfo() const {
    return Internal::Unsupported();
}

/**
 * @brief Reads the space information for the volume containing a path.
 * @param path Existing path on the volume to inspect.
 * @return The volume capacity and available space, or a filesystem error.
 */
Result<StorageInfo> Backend::GetStorageInfo(const std::filesystem::path& path) const {
    if (!XOS::Common::IsValidFilePath(path)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A valid storage path is required"};
    }
#if defined(__wasi__)
    return Internal::Unsupported();
#else
    std::error_code error;
    const auto      space = std::filesystem::space(path, error);
    if (error) {
        return Internal::FileError(error);
    }
    if (space.capacity == static_cast<std::uintmax_t>(-1) ||
        space.available == static_cast<std::uintmax_t>(-1)) {
        return Internal::Unavailable("Storage capacity is unavailable");
    }
    StorageInfo info{.total_bytes_ = space.capacity, .available_bytes_ = space.available};
    if (space.free != static_cast<std::uintmax_t>(-1)) {
        info.free_bytes_ = space.free;
#if !defined(_WIN32) || defined(__CYGWIN__)
        // Win32 can report caller quota for capacity and volume-wide space for free bytes.
        if (space.free <= space.capacity) {
            info.used_bytes_ = space.capacity - space.free;
        }
#endif
    }
    return info;
#endif
}

/**
 * @brief Opens an HTTP or HTTPS page through the operating system.
 * @param url HTTP or HTTPS URL to submit to the default handler.
 * @return Success if the launch request was accepted, or an error.
 */
ActionResult Backend::OpenWebPage(std::string_view url) const {
    const auto  separator = url.find("://");
    std::string scheme(url.substr(0, std::min(separator, std::size_t{5})));
    for (auto& c : scheme) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c + ('a' - 'A'));
        }
    }
    if ((separator != 4 && separator != 5) || (scheme != "http" && scheme != "https") ||
        url.find_first_of(" \\") != std::string_view::npos || HasControl(url) ||
        !Internal::ValidNativeText(url)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "An HTTP or HTTPS URL is required"};
    }
    auto authority = url.substr(separator + 3);
    authority      = authority.substr(0, authority.find_first_of("/?#"));
    if (!ValidWebAuthority(authority)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "The URL must contain a valid host and port"};
    }
    if (scheme != url.substr(0, separator)) {
        return OpenWebPageImpl(scheme + std::string(url.substr(separator)));
    }
    return OpenWebPageImpl(url);
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
ActionResult Backend::OpenWebPageImpl(std::string_view) const {
    return Internal::Unsupported();
}

/**
 * @brief Opens a local path using the system handler.
 * @param path Existing absolute path.
 * @return Success if the launch request was accepted, or an error.
 */
ActionResult Backend::OpenPath(const std::filesystem::path& path) const {
    return DispatchPath(path, false);
}

/**
 * @brief Validates a file open request and chooses the default or explicit native handler.
 * @param path Existing local file, relative to the working directory or absolute.
 * @param options Handler selection mode and identifier for a specific application.
 * @return Success if the request was accepted, or a portable error.
 */
ActionResult Backend::OpenFile(const std::filesystem::path& path, const FileOpenOptions& options)
    const {
    const auto id = std::string_view(options.application_id_);
    switch (options.mode_) {
    case FileOpenMode::DEFAULT_APPLICATION:
        if (id.empty()) {
            return DispatchPath(path, false, true);
        }
        [[fallthrough]];
    case FileOpenMode::CHOOSE_APPLICATION:
        if (!id.empty()) {
            return Error{ErrorCode::INVALID_ARGUMENT, "This mode does not take an application ID"};
        }
        break;
    case FileOpenMode::SPECIFIC_APPLICATION:
        if (id.empty() || id.size() > 255 || !XOS::Common::IsAsciiAlnum(id.substr(0, 1)) ||
            id.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != id.npos) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "A valid registered application ID is required"};
        }
        break;
    default: return Error{ErrorCode::INVALID_ARGUMENT, "Unknown file open mode"};
    }
    if (!XOS::Common::IsValidFilePath(path)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A valid file path is required"};
    }
#if defined(NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS)
    return Internal::GuardNativeResult([&]() -> ActionResult {
        auto resolved = ResolveLaunchPath(path, true);
        if (auto* error = std::get_if<Error>(&resolved)) {
            return std::move(*error);
        }
        return Internal::OpenNativeFile(std::get<std::filesystem::path>(resolved), options);
    });
#else
    return Internal::Unsupported();
#endif
}

/**
 * @brief Reveals a path in the system file manager.
 * @param path Existing absolute path.
 * @return Success if the file manager accepted the request, or an error.
 */
ActionResult Backend::RevealPath(const std::filesystem::path& path) const {
    return DispatchPath(path, true);
}

/**
 * @brief Validates a local path and submits the requested operation.
 * @param path Path requested by the caller.
 * @param reveal Whether to reveal instead of opening.
 * @param regularOnly Whether to restrict the request to regular files.
 * @return Success if dispatch was accepted, or an error.
 */
ActionResult Backend::DispatchPath(const std::filesystem::path& path, bool reveal, bool regularOnly)
    const {
    if (!XOS::Common::IsValidFilePath(path)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A valid file or directory path is required"};
    }
#if defined(__wasi__)
    (void)reveal;
    (void)regularOnly;
    return Internal::Unsupported();
#else
    if (Query(reveal ? Capability::REVEAL_PATH : Capability::OPEN_PATH) ==
        Availability::UNSUPPORTED) {
        return Internal::Unsupported();
    }
    return Internal::GuardNativeResult([&]() -> ActionResult {
        auto resolved = ResolveLaunchPath(path, regularOnly);
        if (auto* error = std::get_if<Error>(&resolved)) {
            return std::move(*error);
        }
        return OpenPathImpl(std::get<std::filesystem::path>(resolved), reveal);
    });
#endif
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
ActionResult Backend::OpenPathImpl(const std::filesystem::path&, bool) const {
    return Internal::Unsupported();
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
ActionResult Backend::OpenSettings(SettingsPage) const {
    return Internal::Unsupported();
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
ActionResult Backend::RequestPowerAction(PowerAction) const {
    return Internal::Unsupported();
}

/**
 * @brief Matches a running process by an exact identifier, path or name.
 * @param match Matching strategy.
 * @param value Valid UTF-8 identifier, path or name for that strategy.
 * @return The reported running state or a platform error.
 */
Result<RunningState> Backend::FindProcess(ProcessMatch match, std::string_view value) const {
    if (value.empty() || HasControl(value) || !Internal::ValidNativeText(value)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A valid process identifier is required"};
    }
    return FindProcessImpl(match, value);
}

/**
 * @brief Enumerates visible processes and returns the records in stable PID order.
 * @return Native process snapshot or a platform capability error.
 */
Result<std::vector<ProcessInfo>> Backend::GetProcesses() const {
#ifdef NXR_PLATFORM_HAS_PROCESS_LIST
    auto result = Internal::InvokeNative(Internal::ReadNativeProcesses);
    if (auto* processes = std::get_if<std::vector<ProcessInfo>>(&result)) {
        std::ranges::sort(*processes, {}, &ProcessInfo::pid_);
    }
    return result;
#else
    return Internal::Unsupported();
#endif
}

/**
 * @brief Reads the current process record associated with a validated PID.
 * @param pid Positive native process identifier.
 * @return Process metadata or a portable failure.
 */
Result<ProcessInfo> Backend::GetProcessInfo(std::uint32_t pid) const {
    if (!pid) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A positive process identifier is required"};
    }
#ifdef NXR_PLATFORM_HAS_PROCESS_LIST
    return Internal::InvokeNative(Internal::ReadNativeProcess, pid);
#else
    return Internal::Unsupported();
#endif
}

/**
 * @brief Acquires the application's OS-backed startup lock without blocking.
 * @param dataDirectory Absolute caller-supplied path or an empty path to use the configured one.
 * @return Single-instance guard, a conflict, or an error preparing the data directory.
 */
Result<SingleInstanceLock> Backend::AcquireSingleInstance(
    [[maybe_unused]] const std::filesystem::path& dataDirectory) const {
#ifdef NXR_PLATFORM_HAS_SINGLE_INSTANCE
    auto directory = dataDirectory.empty() ? GetDirectory(Directory::DATA)
                                           : Result<std::filesystem::path>(dataDirectory);
    if (const auto* error = std::get_if<Error>(&directory)) {
        return *error;
    }
    const auto& path = std::get<std::filesystem::path>(directory);
    if (!path.is_absolute() || !XOS::Common::IsValidFilePath(path)) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "A valid absolute application data directory is required"};
    }
    std::error_code error;
    std::filesystem::create_directories(path, error);
    if (error) {
        return Internal::FileError(error);
    }
    auto result = Internal::GuardNativeResult(
        [&] { return Internal::LockNativeApplication(path / ".nxr-instance.lock"); });
    if (auto* owner = std::get_if<std::shared_ptr<void>>(&result)) {
        return SingleInstanceLock(std::move(*owner));
    }
    return std::get<Error>(std::move(result));
#else
    return Internal::Unsupported();
#endif
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
Result<RunningState> Backend::FindProcessImpl(ProcessMatch, std::string_view) const {
    return Internal::Unsupported();
}

/**
 * @brief Reads startup registration for the current application and user.
 * @return Registration state or a platform error.
 */
Result<StartupState> Backend::GetLoginStartup() const {
    return Internal::Unsupported();
}

/**
 * @brief Supplies the unsupported default for targets that do not implement this operation.
 * @return The unsupported availability or error for the requested operation.
 */
ActionResult Backend::SetLoginStartup(bool) const {
    return Internal::Unsupported();
}

}  // namespace XOS::Platform
