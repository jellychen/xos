/**
 * @file backend.cc
 * @brief Implements Windows filesystem, process, environment, settings, power and login operations.
 */

#include "../../backend-internal.h"
#include "../../environment-native.h"
#include "../../file-open-native.h"
#include "../../storage-internal.h"
#include "common/functional/scope-exit.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "com-apartment.h"
#include "handle.h"
#include "registry-key.h"

#include <windows.h>
#include <knownfolders.h>
#include <objbase.h>
#include <powrprof.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <algorithm>
#include <future>
#include <limits>
#include <mutex>
#include <vector>

namespace XOS::Platform {
namespace {

using namespace Internal;
using Path = std::filesystem::path;

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

/**
 * @brief Maps a Win32 error code to portable permission or system failure.
 * @param error Failure information from the operating system.
 * @return A portable error with the relevant category and diagnostic.
 */
Error WinError(DWORD error) {
    const auto code = error == ERROR_ACCESS_DENIED || error == ERROR_PRIVILEGE_NOT_HELD ||
                              error == ERROR_NOT_ALL_ASSIGNED
                          ? ErrorCode::PERMISSION_DENIED
                          : ErrorCode::SYSTEM_ERROR;
    return {code, std::error_code(static_cast<int>(error), std::system_category()).message()};
}

/**
 * @brief Resolves a registered Windows folder including any user redirection.
 * @param id Known folder identifier from the Windows SDK.
 * @return An absolute filesystem path or a portable support or access error.
 */
Result<Path> ReadKnownDirectory(REFKNOWNFOLDERID id) {
    PWSTR         buffer = nullptr;
    const HRESULT status = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &buffer);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> folder(buffer, CoTaskMemFree);
    if (status == E_ACCESSDENIED) {
        return Error{ErrorCode::PERMISSION_DENIED, "Windows denied access to the known folder"};
    }
    if (status == E_INVALIDARG || status == E_NOTIMPL) {
        return Unsupported();
    }
    if (FAILED(status) || !folder) {
        return Unavailable("The Windows known folder is unavailable");
    }
    Path path(folder.get());
    if (!path.is_absolute()) {
        return Unavailable("Windows did not return an absolute known folder path");
    }
    return path;
}

/**
 * @brief Converts a UTF-8 string to UTF-16 for a Windows API call.
 * @param text Text to parse, convert, or pass to the native provider.
 * @return Owning UTF-16 text, empty when conversion fails.
 */
std::wstring Wide(std::string_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    const auto length = static_cast<int>(text.size());
    const int  size =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
    std::wstring wide(size, L'\0');
    if (size && !MultiByteToWideChar(
                    CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, wide.data(), size)) {
        return {};
    }
    return wide;
}

/**
 * @brief Copies native Windows text into an owning UTF-8 string.
 * @param text Text to parse, convert, or pass to the native provider.
 * @return Owning UTF-8 text, empty when conversion fails.
 */
std::string Utf8(std::wstring_view text) {
    const auto length = static_cast<int>(text.size());
    const int  size   = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    std::string utf8(size, '\0');
    if (size && !WideCharToMultiByte(
                    CP_UTF8,
                    WC_ERR_INVALID_CHARS,
                    text.data(),
                    length,
                    utf8.data(),
                    size,
                    nullptr,
                    nullptr)) {
        return {};
    }
    return utf8;
}

/**
 * @brief Finds a processor model label in the operating-system CPU information.
 * @return The model label when one can be read.
 */
std::optional<std::string> CpuModel() {
    wchar_t name[256]{};
    DWORD   size = sizeof(name);
    if (RegGetValueW(
            HKEY_LOCAL_MACHINE,
            L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
            L"ProcessorNameString",
            RRF_RT_REG_SZ,
            nullptr,
            name,
            &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    auto value = Utf8(name);
    return value.empty() ? std::nullopt : std::optional<std::string>(std::move(value));
}

/**
 * @brief Maps the system processor architecture to its portable label.
 * @param architecture Native processor architecture to translate.
 * @return Portable label for the native processor architecture.
 */
const char* Architecture(WORD architecture) {
    switch (architecture) {
    case PROCESSOR_ARCHITECTURE_AMD64: return "x86_64";
    case PROCESSOR_ARCHITECTURE_ARM64: return "arm64";
    case PROCESSOR_ARCHITECTURE_INTEL: return "x86";
    case PROCESSOR_ARCHITECTURE_ARM:   return "arm";
    default:                           return "";
    }
}

/**
 * @brief Selects a Windows Settings URI for the requested page.
 * @param page Native settings page requested by the caller.
 * @return The native settings URI, or null for an unsupported destination.
 */
const wchar_t* SettingsUri(SettingsPage page) {
    switch (page) {
    case SettingsPage::HOME:      return L"ms-settings:";
    case SettingsPage::ABOUT:     return L"ms-settings:about";
    case SettingsPage::DISPLAY:   return L"ms-settings:display";
    case SettingsPage::SOUND:     return L"ms-settings:sound";
    case SettingsPage::STORAGE:   return L"ms-settings:storagesense";
    case SettingsPage::WIFI:      return L"ms-settings:network-wifi";
    case SettingsPage::BLUETOOTH: return L"ms-settings:bluetooth";
    case SettingsPage::APPS:      return L"ms-settings:appsfeatures";
    case SettingsPage::DATE_TIME: return L"ms-settings:dateandtime";
    case SettingsPage::BATTERY:   return L"ms-settings:batterysaver";
    default:                      return nullptr;
    }
}

/**
 * @brief Checks whether the process can use the interactive Windows desktop.
 * @return True when the process can use the interactive Windows desktop.
 */
bool InteractiveSession() {
    USEROBJECTFLAGS flags{};
    const auto      station = GetProcessWindowStation();
    return station &&
           GetUserObjectInformationW(station, UOI_FLAGS, &flags, sizeof(flags), nullptr) &&
           (flags.dwFlags & WSF_VISIBLE) != 0;
}

/**
 * @brief Translates a Windows Shell launch or selection failure.
 * @param error Win32 error from the Shell or application registration lookup.
 * @return A portable handler, cancellation, resource or system error.
 */
Error FileOpenFailure(DWORD error) {
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_NO_ASSOCIATION:
        return Unavailable("Windows could not resolve the file or its requested application");
    case ERROR_CANCELLED: return {ErrorCode::CANCELLED, "Application selection was cancelled"};
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY:
        return {ErrorCode::RESOURCE_EXHAUSTED, "The Windows Shell ran out of memory"};
    case ERROR_CALL_NOT_IMPLEMENTED: return Unsupported();
    default:                         return WinError(error);
    }
}

/**
 * @brief Invokes a Shell action in an STA without changing the caller's COM apartment.
 * @tparam Operation Callable that submits the action and returns a portable result.
 * @param action Borrowed operation to complete before this function returns.
 * @return The Shell result or an error initializing its thread or apartment.
 */
template <class Operation>
ActionResult InShellApartment(const Operation& action) {
    return GuardNativeResult([&]() -> ActionResult {
        const ComApartment current;
        if (current.initialized_ != RPC_E_CHANGED_MODE) {
            return SUCCEEDED(current.initialized_)
                       ? action()
                       : FileOpenFailure(HRESULT_CODE(current.initialized_));
        }
        // Shell extensions may require an STA. Only callers already in another apartment need a
        // worker. Shell windows have no parent HWND in the calling apartment.
        return std::async(
                   std::launch::async,
                   [&]() -> ActionResult {
                       const ComApartment worker;
                       return SUCCEEDED(worker.initialized_)
                                  ? action()
                                  : FileOpenFailure(HRESULT_CODE(worker.initialized_));
                   })
            .get();
    });
}

/**
 * @brief Submits a local path or registered URI to the default Shell handler.
 * @param uri Validated native URI to open.
 * @return Successful Shell dispatch or its portable error.
 */
ActionResult OpenUri(const wchar_t* uri) {
    if (!InteractiveSession()) {
        return Unavailable("Opening a URI requires an interactive Windows session");
    }
    return InShellApartment([&]() -> ActionResult {
        SHELLEXECUTEINFOW request{};
        request.cbSize = sizeof(request);
        request.fMask  = SEE_MASK_NOASYNC;
        request.lpVerb = L"open";
        request.lpFile = uri;
        request.nShow  = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&request)) {
            return FileOpenFailure(GetLastError());
        }
        return std::monostate{};
    });
}

/**
 * @brief Compares native process identifiers using Windows ordinal case folding.
 * @param a First input for the check or comparison.
 * @param b Second input for the check or comparison.
 * @return True when Windows considers the identifiers equal.
 */
bool EqualOrdinal(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(
               a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

/**
 * @brief Checks whether the process token permits initiating a shutdown.
 * @return Current service availability, including permission or support limits.
 */
Availability ShutdownAvailability() {
    Handle token;
    LUID   privilege{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.value_) ||
        !LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &privilege)) {
        return Availability::UNAVAILABLE;
    }
    DWORD size = 0;
    GetTokenInformation(token.value_, TokenPrivileges, nullptr, 0, &size);
    if (!size) {
        return Availability::UNAVAILABLE;
    }
    // Keep the token information suitably aligned for TOKEN_PRIVILEGES.
    std::vector<DWORD> buffer((size + sizeof(DWORD) - 1) / sizeof(DWORD));
    if (!GetTokenInformation(token.value_, TokenPrivileges, buffer.data(), size, &size)) {
        return Availability::UNAVAILABLE;
    }
    const auto& entries = *reinterpret_cast<const TOKEN_PRIVILEGES*>(buffer.data());
    for (DWORD i = 0; i < entries.PrivilegeCount; ++i) {
        const auto& entry = entries.Privileges[i];
        if (entry.Luid.LowPart == privilege.LowPart && entry.Luid.HighPart == privilege.HighPart &&
            !(entry.Attributes & SE_PRIVILEGE_REMOVED)) {
            return Availability::AVAILABLE;
        }
    }
    return Availability::AUTHORIZATION_REQUIRED;
}

/**
 * @brief Enables the required token privilege before requesting sleep or shutdown.
 * @param action System action requested by the caller.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult RequestPrivilegedPower(PowerAction action) {
    static std::mutex shutdown_mutex;
    std::lock_guard   lock(shutdown_mutex);
    Handle            token;
    TOKEN_PRIVILEGES  enable{}, previous{};
    if (!OpenProcessToken(
            GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &token.value_) ||
        !LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &enable.Privileges[0].Luid)) {
        return WinError(GetLastError());
    }
    enable.PrivilegeCount           = 1;
    enable.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    DWORD size                      = 0;
    if (!AdjustTokenPrivileges(token.value_, FALSE, &enable, sizeof(previous), &previous, &size) ||
        GetLastError() != ERROR_SUCCESS) {
        return WinError(GetLastError());
    }
    const bool started = action == PowerAction::SLEEP
                             ? SetSuspendState(FALSE, FALSE, FALSE)
                             : ExitWindowsEx(
                                   action == PowerAction::SHUTDOWN ? EWX_POWEROFF : EWX_REBOOT,
                                   SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_FLAG_PLANNED);
    const auto error   = started ? ERROR_SUCCESS : GetLastError();
    if (previous.PrivilegeCount) {
        AdjustTokenPrivileges(token.value_, FALSE, &previous, 0, nullptr, nullptr);
    }
    if (!started) {
        return WinError(error);
    }
    return std::monostate{};
}

class WindowsBackend final : public Backend {
public:

    /**
     * @brief Stores the application identity and executable used by Windows operations.
     * @param options Configuration stored by the backend.
     */
    explicit WindowsBackend(BackendOptions options) : options_(std::move(options)) {
    }

    /**
     * @brief Identifies this implementation’s operating-system target.
     * @return Operating-system identifier for the selected adapter.
     */
    OperatingSystem System() const noexcept override {
        return OperatingSystem::WINDOWS;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param capability Operation or permission to query.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO:
        case Capability::MEMORY_INFO: return Availability::AVAILABLE;
        case Capability::OPEN_WEB_PAGE:
        case Capability::OPEN_PATH:
        case Capability::REVEAL_PATH:
            return InteractiveSession() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
        case Capability::LOGIN_STARTUP: {
            const auto  state = GetLoginStartup();
            const auto* error = std::get_if<Error>(&state);
            return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
        }
        default: return Backend::Query(capability);
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param page Native settings page requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(SettingsPage page) const override {
        if (!SettingsUri(page)) {
            return Availability::UNSUPPORTED;
        }
        return InteractiveSession() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param action System action requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(PowerAction action) const override {
        switch (action) {
        case PowerAction::SLEEP:
            if (!IsPwrSuspendAllowed()) {
                return Availability::UNAVAILABLE;
            }
            [[fallthrough]];
        case PowerAction::SHUTDOWN:
        case PowerAction::RESTART:
            return InteractiveSession() ? ShutdownAvailability() : Availability::UNAVAILABLE;
        case PowerAction::LOCK:
        case PowerAction::LOG_OUT:
            return InteractiveSession() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
        default: return Availability::UNSUPPORTED;
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param match Strategy used to compare process identifiers.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(ProcessMatch match) const override {
        return match == ProcessMatch::PROCESS_NAME || match == ProcessMatch::EXECUTABLE_PATH
                   ? Availability::AVAILABLE
                   : Availability::UNSUPPORTED;
    }

    /**
     * @brief Resolves the requested directory using the target’s filesystem conventions.
     * @param directory Directory kind or location to inspect.
     * @return Absolute native path or an error if the directory cannot be resolved.
     */
    Result<Path> GetDirectory(Directory directory) const override {
        const wchar_t* component = nullptr;
        switch (directory) {
        case Directory::TEMPORARY:        return Backend::GetDirectory(directory);
        case Directory::HOME:             return ReadKnownDirectory(FOLDERID_Profile);
        case Directory::DOWNLOADS:        return ReadKnownDirectory(FOLDERID_Downloads);
        case Directory::DESKTOP:          return ReadKnownDirectory(FOLDERID_Desktop);
        case Directory::DOCUMENTS:        return ReadKnownDirectory(FOLDERID_Documents);
        case Directory::PICTURES:         return ReadKnownDirectory(FOLDERID_Pictures);
        case Directory::MUSIC:            return ReadKnownDirectory(FOLDERID_Music);
        case Directory::VIDEOS:           return ReadKnownDirectory(FOLDERID_Videos);
        case Directory::PUBLIC_SHARE:     return ReadKnownDirectory(FOLDERID_Public);
        case Directory::TEMPLATES:        return ReadKnownDirectory(FOLDERID_Templates);
        case Directory::LOCAL_APP_DATA:   return ReadKnownDirectory(FOLDERID_LocalAppData);
        case Directory::ROAMING_APP_DATA: return ReadKnownDirectory(FOLDERID_RoamingAppData);
        case Directory::SHARED_APP_DATA:  return ReadKnownDirectory(FOLDERID_ProgramData);
        case Directory::CACHE:            component = L"Cache"; break;
        case Directory::CONFIGURATION:    component = L"Config"; break;
        case Directory::DATA:             component = L"Data"; break;
        default:                          return Unsupported();
        }
        if (!HasApplicationId()) {
            return Unavailable("A valid application ID is required");
        }
        auto root = ReadKnownDirectory(FOLDERID_LocalAppData);
        if (auto* path = std::get_if<Path>(&root)) {
            *path /= Wide(options_.application_id_);
            *path /= component;
        }
        return root;
    }

    /**
     * @brief Reads the operating-system and processor snapshot from the target.
     * @return The operating-system and processor snapshot or an error.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        using GetVersion       = LONG(WINAPI*)(OSVERSIONINFOW*);
        const auto get_version = reinterpret_cast<GetVersion>(
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
        OSVERSIONINFOW version{};
        version.dwOSVersionInfoSize = sizeof(version);
        SYSTEM_INFO system{};
        GetNativeSystemInfo(&system);
        SystemInfo info{
            "Windows",
            "",
            Architecture(system.wProcessorArchitecture),
            CpuModel(),
            static_cast<unsigned int>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)),
            std::chrono::seconds(static_cast<std::int64_t>(GetTickCount64() / 1000))};
        if (get_version && get_version(&version) == 0) {
            info.version_ = std::to_string(version.dwMajorVersion) + "." +
                            std::to_string(version.dwMinorVersion) + "." +
                            std::to_string(version.dwBuildNumber);
        }
        return info;
    }

    /**
     * @brief Reports the physical memory information available on this target.
     * @return The physical memory snapshot or a provider error.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        MEMORYSTATUSEX status{};
        status.dwLength = sizeof(status);
        if (!GlobalMemoryStatusEx(&status)) {
            return WinError(GetLastError());
        }
        MemoryInfo memory{
            .total_bytes_ = status.ullTotalPhys, .available_bytes_ = status.ullAvailPhys};
        if (status.ullAvailPhys <= status.ullTotalPhys) {
            memory.used_bytes_ = status.ullTotalPhys - status.ullAvailPhys;
        }
        SYSTEM_INFO system{};
        GetNativeSystemInfo(&system);
        if (system.dwPageSize) {
            memory.page_size_bytes_ = system.dwPageSize;
        }
        ULONGLONG installedKiB = 0;
        if (GetPhysicallyInstalledSystemMemory(&installedKiB) &&
            installedKiB <= std::numeric_limits<std::uint64_t>::max() / 1024) {
            memory.installed_bytes_ = installedKiB * 1024;
        }
        PERFORMANCE_INFORMATION performance{};
        if (GetPerformanceInfo(&performance, sizeof(performance)) && performance.PageSize) {
            memory.cached_bytes_    = std::uint64_t{performance.SystemCache} * performance.PageSize;
            memory.committed_bytes_ = std::uint64_t{performance.CommitTotal} * performance.PageSize;
            memory.commit_limit_bytes_ =
                std::uint64_t{performance.CommitLimit} * performance.PageSize;
        }
        return memory;
    }

    /**
     * @brief Dispatches a supported settings destination through the native desktop or app.
     * @param page Native settings page requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenSettings(SettingsPage page) const override {
        const auto* uri = SettingsUri(page);
        return uri ? OpenUri(uri) : ActionResult(Unsupported());
    }

    /**
     * @brief Dispatches the validated power action through the native session.
     * @param action System action requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult RequestPowerAction(PowerAction action) const override {
        switch (action) {
        case PowerAction::SLEEP:
            if (!IsPwrSuspendAllowed()) {
                return Unavailable("Sleep is unavailable on this system");
            }
            [[fallthrough]];
        case PowerAction::SHUTDOWN:
        case PowerAction::RESTART:
            if (!InteractiveSession()) {
                return Unavailable("This operation requires an interactive Windows session");
            }
            return RequestPrivilegedPower(action);
        case PowerAction::LOCK:
        case PowerAction::LOG_OUT:
            if (!InteractiveSession()) {
                return Unavailable("This operation requires an interactive Windows session");
            }
            if (!(action == PowerAction::LOCK ? LockWorkStation() : ExitWindowsEx(EWX_LOGOFF, 0))) {
                return WinError(GetLastError());
            }
            return std::monostate{};
        default: return Unsupported();
        }
    }

    /**
     * @brief Inspects the application’s current-user login registration.
     * @return The reported login registration state or a platform error.
     */
    Result<StartupState> GetLoginStartup() const override {
        if (!HasApplicationId()) {
            return Unavailable("A valid application ID is required");
        }
        const auto key    = Wide(options_.application_id_);
        DWORD      size   = 0;
        const auto status = RegGetValueW(
            HKEY_CURRENT_USER, kRunKey, key.c_str(), RRF_RT_REG_SZ, nullptr, nullptr, &size);
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
            return StartupState::DISABLED;
        }
        if (status != ERROR_SUCCESS) {
            return WinError(status);
        }
        return size > sizeof(wchar_t) ? StartupState::REGISTERED : StartupState::DISABLED;
    }

    /**
     * @brief Updates or removes the application’s current-user login registration.
     * @param enabled Whether the requested setting should be enabled.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult SetLoginStartup(bool enabled) const override {
        if (!HasApplicationId()) {
            return Unavailable("A valid application ID is required");
        }
        RegistryKey key;
        auto        status =
            enabled ? RegCreateKeyExW(
                          HKEY_CURRENT_USER,
                          kRunKey,
                          0,
                          nullptr,
                          0,
                          KEY_SET_VALUE,
                          nullptr,
                          &key.value_,
                          nullptr)
                           : RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key.value_);
        if (!enabled && (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)) {
            return std::monostate{};
        }
        if (status != ERROR_SUCCESS) {
            return WinError(status);
        }
        const auto entry = Wide(options_.application_id_);
        if (enabled) {
            auto executable = options_.startup_executable_;
            if (executable.empty()) {
                std::wstring path(32768, L'\0');
                const auto   size =
                    GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
                if (!size || size == path.size()) {
                    return WinError(GetLastError());
                }
                path.resize(size);
                executable = std::move(path);
            }
            if (!executable.is_absolute() ||
                std::any_of(executable.native().begin(), executable.native().end(), [](wchar_t c) {
                    return c < 32 || c == L'"';
                })) {
                return Error{
                    ErrorCode::INVALID_ARGUMENT, "A valid absolute startup executable is required"};
            }
            std::error_code error;
            if (!std::filesystem::is_regular_file(executable, error)) {
                return error ? FileError(error)
                             : Unavailable("The login executable is unavailable");
            }
            const auto command = L"\"" + executable.native() + L"\"";
            if (command.size() > 260) {
                return Error{
                    ErrorCode::INVALID_ARGUMENT, "The login command exceeds the Windows Run limit"};
            }
            status = RegSetValueExW(
                key.value_,
                entry.c_str(),
                0,
                REG_SZ,
                reinterpret_cast<const BYTE*>(command.c_str()),
                static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
        } else {
            status = RegDeleteValueW(key.value_, entry.c_str());
            if (status == ERROR_FILE_NOT_FOUND) {
                status = ERROR_SUCCESS;
            }
        }
        if (status != ERROR_SUCCESS) {
            return WinError(status);
        }
        return std::monostate{};
    }

private:

    /**
     * @brief Checks the application identity before using it as a registry value name.
     * @return True when the configured identifier can name a startup value.
     */
    bool HasApplicationId() const {
        return ValidApplicationId(options_.application_id_);
    }

    /**
     * @brief Submits a validated URL through the target’s native open mechanism.
     * @param url Validated destination URL supplied by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenWebPageImpl(std::string_view url) const override {
        const auto wide = Wide(url);
        if (wide.empty()) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Invalid UTF-8 URL"};
        }
        return OpenUri(wide.c_str());
    }

    /**
     * @brief Opens or reveals the validated path through the system file handler.
     * @param path Local filesystem path for this operation.
     * @param reveal Whether to select the path in the file manager.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenPathImpl(const Path& path, bool reveal) const override {
        if (!reveal) {
            return OpenUri(path.c_str());
        }
        if (!InteractiveSession()) {
            return Unavailable("Opening Explorer requires an interactive Windows session");
        }
        const ComApartment com;
        auto*              item = ILCreateFromPathW(path.c_str());
        if (!item) {
            return Unavailable("Windows Explorer could not resolve the path");
        }
        const HRESULT status = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
        ILFree(item);
        if (FAILED(status)) {
            return Error{
                status == E_ACCESSDENIED ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE,
                "Windows Explorer could not select the item"};
        }
        return std::monostate{};
    }

    /**
     * @brief Enumerates native process records and compares the requested exact identifier.
     * @param match Strategy used to compare process identifiers.
     * @param value Validated exact identifier, absolute path, or process name.
     * @return Whether the native process matched, or an error reading its state.
     */
    Result<RunningState> FindProcessImpl(ProcessMatch match, std::string_view value)
        const override {
        if (Query(match) == Availability::UNSUPPORTED) {
            return Unsupported();
        }
        const auto wide    = Wide(value);
        const auto by_path = match == ProcessMatch::EXECUTABLE_PATH;
        const Path path(wide);
        if (wide.empty() || (by_path && !path.is_absolute())) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "A valid process name or absolute path is required"};
        }
        std::error_code error;
        auto expected = by_path ? std::filesystem::weakly_canonical(path, error) : Path{};
        if (error) {
            expected = path.lexically_normal();
        }
        const auto      name = by_path ? expected.filename().native() : wide;
        Handle          snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
        PROCESSENTRY32W process{};
        process.dwSize = sizeof(process);
        if (snapshot.value_ == INVALID_HANDLE_VALUE ||
            !Process32FirstW(snapshot.value_, &process)) {
            return RunningState::UNKNOWN;
        }
        bool incomplete = false;
        do {
            if (!EqualOrdinal(name, process.szExeFile)) {
                continue;
            }
            if (!by_path) {
                return RunningState::RUNNING;
            }
            Handle handle{
                OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process.th32ProcessID)};
            std::wstring image(32768, L'\0');
            DWORD        size = static_cast<DWORD>(image.size());
            if (!handle.value_ ||
                !QueryFullProcessImageNameW(handle.value_, 0, image.data(), &size)) {
                incomplete |= GetLastError() != ERROR_INVALID_PARAMETER;
                continue;
            }
            image.resize(size);
            if (EqualOrdinal(expected.native(), Path(image).lexically_normal().native()) ||
                EqualOrdinal(wide, image)) {
                return RunningState::RUNNING;
            }
        } while (Process32NextW(snapshot.value_, &process));
        return incomplete || GetLastError() != ERROR_NO_MORE_FILES ? RunningState::UNKNOWN
                                                                   : RunningState::NOT_RUNNING;
    }

    BackendOptions options_;
};

}  // namespace

/**
 * @brief Checks whether the process belongs to an interactive Shell session.
 * @param mode Explicit application or system chooser mode.
 * @return Availability of the Windows Shell for the current process.
 */
Availability Internal::QueryNativeFileOpen(FileOpenMode mode) {
    if (mode == FileOpenMode::DEFAULT_APPLICATION) {
        return Availability::UNSUPPORTED;
    }
    return InteractiveSession() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
}

/**
 * @brief Opens a file using an explicit registered Shell class or Windows' Open With dialog.
 * @param path Validated absolute path to a regular file.
 * @param options Handler selection strategy and optional ProgID.
 * @return Result of the Shell operation or application selection.
 */
ActionResult Internal::OpenNativeFile(const Path& path, const FileOpenOptions& options) {
    if (!InteractiveSession()) {
        return Unavailable("Opening a file requires an interactive Windows session");
    }
    return InShellApartment([&]() -> ActionResult {
        if (options.mode_ == FileOpenMode::CHOOSE_APPLICATION) {
            const OPENASINFO request{path.c_str(), nullptr, OAIF_EXEC};
            const auto       result = SHOpenWithDialog(nullptr, &request);
            if (result == S_OK) {
                return std::monostate{};
            }
            if (result == E_NOTIMPL) {
                return Unsupported();
            }
            if (result == S_FALSE || result == E_ABORT) {
                return FileOpenFailure(ERROR_CANCELLED);
            }
            return FileOpenFailure(HRESULT_CODE(result));
        }

        // An explicit request must resolve a registered open verb before asking the Shell to
        // launch.
        const auto  appId = Wide(options.application_id_);
        RegistryKey app;
        RegistryKey verb;
        auto error = RegOpenKeyExW(HKEY_CLASSES_ROOT, appId.c_str(), 0, KEY_READ, &app.value_);
        if (error == ERROR_FILE_NOT_FOUND && appId.size() > 4 &&
            EqualOrdinal(std::wstring_view(appId).substr(appId.size() - 4), L".exe")) {
            const auto registeredExecutable = L"Applications\\" + appId;
            error                           = RegOpenKeyExW(
                HKEY_CLASSES_ROOT, registeredExecutable.c_str(), 0, KEY_READ, &app.value_);
        }
        if (error == ERROR_SUCCESS) {
            error = RegOpenKeyExW(app.value_, L"shell\\open", 0, KEY_READ, &verb.value_);
        }
        if (error != ERROR_SUCCESS) {
            return FileOpenFailure(static_cast<DWORD>(error));
        }
        SHELLEXECUTEINFOW request{};
        request.cbSize    = sizeof(request);
        request.fMask     = SEE_MASK_CLASSKEY | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        request.lpVerb    = L"open";
        request.lpFile    = path.c_str();
        request.nShow     = SW_SHOWNORMAL;
        request.hkeyClass = app.value_;
        if (!ShellExecuteExW(&request)) {
            return FileOpenFailure(GetLastError());
        }
        return std::monostate{};
    });
}

/**
 * @brief Reads the current value through the case-insensitive Win32 environment.
 * @param name Nonempty UTF-8 name without NUL bytes or equal signs.
 * @return Owned UTF-8 value, an empty optional for a missing variable, or a platform error.
 */
Result<std::optional<std::string>> Internal::ReadNativeEnvironmentValue(std::string_view name) {
    const auto key = Wide(name);
    if (key.empty()) {
        return Error{ErrorCode::INVALID_ARGUMENT, "Invalid UTF-8 environment variable name"};
    }
    std::wstring value(128, L'\0');
    for (;;) {
        // Zero is also the length of a present empty variable.
        SetLastError(ERROR_SUCCESS);
        const auto length =
            GetEnvironmentVariableW(key.c_str(), value.data(), static_cast<DWORD>(value.size()));
        if (!length) {
            const auto error = GetLastError();
            if (error == ERROR_ENVVAR_NOT_FOUND) {
                return std::nullopt;
            }
            if (error == ERROR_SUCCESS) {
                return std::optional<std::string>(std::in_place);
            }
            return WinError(error);
        }
        if (length < value.size()) {
            auto text = Utf8(std::wstring_view(value.data(), length));
            if (text.empty()) {
                return Error{ErrorCode::SYSTEM_ERROR, "Invalid UTF-16 environment variable value"};
            }
            return std::optional<std::string>(std::move(text));
        }
        // A short buffer returns the required length including the terminator.
        value.resize(length);
    }
}

/**
 * @brief Copies the Win32 environment block into owned UTF-8 entries.
 * @return Owned snapshot or a native read or encoding error.
 */
Result<std::vector<EnvironmentVariable>> Internal::ListNativeEnvironmentVariables() {
    const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> block(
        GetEnvironmentStringsW(), FreeEnvironmentStringsW);
    if (!block) {
        return WinError(GetLastError());
    }

    std::vector<EnvironmentVariable> variables;
    for (const auto* next = block.get(); *next;) {
        const std::wstring_view entry(next);
        next += entry.size() + 1;
        const auto split = entry.find(L'=');
        // Entries beginning with '=' store Win32 drive working directories.
        if (split == 0 || split == std::wstring_view::npos) {
            continue;
        }
        auto name  = Utf8(entry.substr(0, split));
        auto value = Utf8(entry.substr(split + 1));
        if (name.empty() || (value.empty() && split + 1 < entry.size())) {
            return Error{ErrorCode::SYSTEM_ERROR, "Invalid UTF-16 environment variable entry"};
        }
        variables.push_back({std::move(name), std::move(value)});
    }
    return variables;
}

/**
 * @brief Enumerates Win32 volumes and the mount points associated with each volume GUID.
 * @return Owned metadata or the native enumeration error.
 */
Result<std::vector<StorageVolumeInfo>> Internal::ReadNativeStorageVolumes() {
    wchar_t    volumeName[MAX_PATH + 1]{};
    const auto search = FindFirstVolumeW(volumeName, MAX_PATH + 1);
    if (search == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_NO_MORE_FILES) {
            return std::vector<StorageVolumeInfo>{};
        }
        return WinError(error);
    }
    const XOS::Common::ScopeExit close([search]() noexcept { FindVolumeClose(search); });

    // Metadata queries for empty removable media must not show a system dialog.
    DWORD      previousMode = 0;
    const bool quiet =
        SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS, &previousMode);
    const XOS::Common::ScopeExit restoreMode([quiet, previousMode]() noexcept {
        if (quiet) {
            SetThreadErrorMode(previousMode, nullptr);
        }
    });

    std::vector<StorageVolumeInfo> volumes;
    do {
        auto              id = Utf8(volumeName);
        StorageVolumeInfo volume{.id_ = id, .source_ = std::move(id)};

        // Mount aliases are a MULTI_SZ and can change between the sizing and copy calls.
        std::vector<wchar_t> paths(256);
        for (int attempt = 0; attempt < 4; ++attempt) {
            DWORD required = 0;
            if (GetVolumePathNamesForVolumeNameW(
                    volumeName, paths.data(), static_cast<DWORD>(paths.size()), &required)) {
                for (const auto* next = paths.data(); *next;) {
                    const std::wstring_view path(next);
                    volume.mount_points_.emplace_back(path);
                    next += path.size() + 1;
                }
                break;
            }
            if (GetLastError() != ERROR_MORE_DATA || required <= paths.size()) {
                break;
            }
            paths.resize(required);
        }

        const auto type = GetDriveTypeW(volumeName);
        if (type != DRIVE_UNKNOWN && type != DRIVE_NO_ROOT_DIR) {
            volume.local_     = type != DRIVE_REMOTE;
            volume.removable_ = type == DRIVE_REMOVABLE || type == DRIVE_CDROM;
        }
        wchar_t label[MAX_PATH + 1]{}, filesystem[MAX_PATH + 1]{};
        DWORD   flags = 0;
        if (quiet && type != DRIVE_REMOTE &&
            GetVolumeInformationW(
                volumeName,
                label,
                MAX_PATH + 1,
                nullptr,
                nullptr,
                &flags,
                filesystem,
                MAX_PATH + 1)) {
            if (*label) {
                volume.label_ = Utf8(label);
            }
            volume.filesystem_ = Utf8(filesystem);
            volume.read_only_  = (flags & FILE_READ_ONLY_VOLUME) != 0;
        }
        volumes.push_back(std::move(volume));
    } while (FindNextVolumeW(search, volumeName, MAX_PATH + 1));

    const auto error = GetLastError();
    if (error != ERROR_NO_MORE_FILES) {
        return WinError(error);
    }
    return volumes;
}

/**
 * @brief Creates an owning instance of the selected native backend.
 * @param options Configuration stored by the backend.
 * @return The caller-owned backend adapter.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions options) {
    return std::make_unique<WindowsBackend>(std::move(options));
}

}  // namespace XOS::Platform
