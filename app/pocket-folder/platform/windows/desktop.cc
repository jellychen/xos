/**
 * @file desktop.cc
 * @brief Resolve Windows application paths, disk identity and shell actions.
 */

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../runtime.h"
#include "../../biz/settings/files.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Query installed physical memory for the per-disk automatic cache policy.
 * @return Bytes of physical memory or zero when unavailable.
 */
std::uint64_t PhysicalMemory() noexcept {
    /*
     * GlobalMemoryStatusEx requires callers to specify the structure size.
     */
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
}

namespace {

/**
 * @brief Resolve the current executable without MAX_PATH truncation.
 * @return Absolute program path or empty on failure.
 */
std::filesystem::path Executable() {
    std::wstring path(32768, L'\0');
    const auto   length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length == path.size()) {
        return {};
    }
    path.resize(length);
    return std::filesystem::path(std::move(path));
}

/**
 * @brief Per-user startup registration controlled only from the explicit settings switch.
 */
constexpr wchar_t kStartup[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kName[]    = L"PocketFolder";

/**
 * @brief Return the exact command owned by this installation.
 * @return Quoted executable, empty if unresolved.
 */
std::wstring CommandLine() {
    const auto file = Executable();
    return file.empty() ? std::wstring{} : L"\"" + file.native() + L"\"";
}

}  // namespace

/**
 * @brief Read this installation's login preference, leaving other registrations untouched.
 * @return Registration state.
 */
LoginState LoginStatus() {
    const auto command = CommandLine();
    if (command.empty() || command.size() >= 260) {
        return LoginState::UNAVAILABLE;
    }
    wchar_t    value[261]{};
    DWORD      length = sizeof(value);
    const auto status =
        RegGetValueW(HKEY_CURRENT_USER, kStartup, kName, RRF_RT_REG_SZ, nullptr, value, &length);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        return LoginState::DISABLED;
    }
    return status == ERROR_SUCCESS && command == value ? LoginState::ENABLED
                                                       : LoginState::UNAVAILABLE;
}

/**
 * @brief Change startup for the current user only.
 * @param enabled New switch state.
 * @return True after verifying the system entry.
 */
bool SetLoginEnabled(bool enabled) {
    const auto state = LoginStatus();
    if (state == LoginState::UNAVAILABLE) {
        return false;
    }
    if ((state == LoginState::ENABLED) == enabled) {
        return true;
    }
    const auto command = CommandLine();
    const auto status  = enabled ? RegSetKeyValueW(
                                       HKEY_CURRENT_USER,
                                       kStartup,
                                       kName,
                                       REG_SZ,
                                       command.c_str(),
                                       static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)))
                                 : RegDeleteKeyValueW(HKEY_CURRENT_USER, kStartup, kName);
    return status == ERROR_SUCCESS &&
           LoginStatus() == (enabled ? LoginState::ENABLED : LoginState::DISABLED);
}

/**
 * @brief Open the Windows startup application preferences.
 */
void ReviewLogin() {
    (void)ShellExecuteW(
        nullptr, L"open", L"ms-settings:startupapps", nullptr, nullptr, SW_SHOWNORMAL);
}

/**
 * @brief Locate resources beside the executable.
 * @return Asset directory.
 */
std::filesystem::path Assets() {
    return Executable().parent_path() / L"assets";
}

/**
 * @brief Locate the current user's local profile.
 * @return Application directory or empty if unavailable.
 */
std::filesystem::path Profile() {
    PWSTR location = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &location))) {
        return {};
    }
    std::filesystem::path path(location);
    CoTaskMemFree(location);
    return path / L"PocketFolder";
}

/**
 * @brief Locate the system desktop for one-click workspace access.
 * @return Desktop path or empty if unavailable.
 */
std::filesystem::path DesktopDirectory() {
    PWSTR location = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &location))) {
        return {};
    }
    std::filesystem::path path(location);
    CoTaskMemFree(location);
    return path;
}

/**
 * @brief Select the initial translation catalog from the UI language.
 * @return One of the two supported locale codes.
 */
std::string Language() {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE ? "zh" : "en";
}

/**
 * @brief Identify a volume across renames without relying on path spelling.
 * @param path Existing host file.
 * @return Key including serial, file index and creation timestamp.
 */
std::string DiskIdentity(const std::filesystem::path& path) {
    HANDLE handle = CreateFileW(
        path.c_str(),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return {};
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const bool                 ok = GetFileInformationByHandle(handle, &info) != FALSE;
    CloseHandle(handle);
    if (!ok || !(info.nFileIndexHigh || info.nFileIndexLow)) {
        return {};
    }
    return "disk.v1." + std::to_string(info.dwVolumeSerialNumber) + "." +
           std::to_string(info.nFileIndexHigh) + "." + std::to_string(info.nFileIndexLow) + "." +
           std::to_string(info.ftCreationTime.dwHighDateTime) + "." +
           std::to_string(info.ftCreationTime.dwLowDateTime) + ".";
}

/**
 * @brief Atomically reserve a new disk without overwriting another file.
 * @param path Destination.
 * @return Typed file creation result.
 */
Strata::Dev::Status Reserve(const std::filesystem::path& path) {
    using Status = Strata::Dev::Status;
    HANDLE file  = CreateFileW(
        path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        return CloseHandle(file) ? Status::SUCCESS : Status::IO_ERROR;
    }
    switch (GetLastError()) {
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:   return Status::ALREADY_EXISTS;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return Status::NO_SPACE;
    case ERROR_ACCESS_DENIED:    return Status::ACCESS_DENIED;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:   return Status::NOT_FOUND;
    default:                     return Status::IO_ERROR;
    }
}

/**
 * @brief Submit an existing absolute directory to Explorer.
 * @param path UTF-8 mount point.
 * @return True if the shell accepted the request.
 */
bool ShowFolder(const std::string& path) {
    const auto      folder = HostPath(path);
    std::error_code error;
    return folder.is_absolute() && std::filesystem::is_directory(folder, error) &&
           reinterpret_cast<INT_PTR>(ShellExecuteW(
               nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

}  // namespace XOS::PocketFolder::Platform
