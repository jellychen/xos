/**
 * @file desktop-shortcut.cc
 * @brief Creates Windows Shell links on the current user's desktop.
 */

#include "../../desktop-shortcut-internal.h"
#include "../../backend-internal.h"
#include "../../../../../common/files/temporary-directory.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "com-apartment.h"
#include "com-pointer.h"

#include <shlobj.h>

namespace XOS::Platform::Internal {
namespace {

using Path = std::filesystem::path;

/**
 * @brief Converts a validated UTF-8 basename to a native Shell Link filename.
 * @param name Portable shortcut display name.
 * @return Filename with the Shell Link extension.
 */
Path ShellLinkFilename(std::string_view name) {
    return Path(std::u8string(name.begin(), name.end()) + u8".lnk");
}

/**
 * @brief Maps a Shell Link HRESULT to a portable operation error.
 * @param status Failure returned by COM.
 * @return Native error details and a portable failure category.
 */
Error ShellLinkError(HRESULT status) {
    if (status == REGDB_E_CLASSNOTREG || status == E_NOTIMPL) {
        return Unsupported();
    }
    if (HRESULT_FACILITY(status) == FACILITY_WIN32) {
        return FileError({HRESULT_CODE(status), std::system_category()});
    }
    return {ErrorCode::SYSTEM_ERROR, "Windows Shell Link failed (" + std::to_string(status) + ")"};
}

/**
 * @brief Opens the system COM class responsible for Shell Links.
 * @param link Receives an owned native interface.
 * @return Result returned by the COM service.
 */
HRESULT OpenShellLink(ComPointer<IShellLinkW>& link) {
    return CoCreateInstance(
        CLSID_ShellLink,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IShellLinkW,
        reinterpret_cast<void**>(&link.value_));
}

/**
 * @brief Finds the executable of the running Windows process.
 * @return Absolute path or a native error.
 */
Result<Path> RunningExecutable() {
    std::wstring path(32768, L'\0');
    const auto   size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size == path.size()) {
        return FileError({static_cast<int>(GetLastError()), std::system_category()});
    }
    path.resize(size);
    return Path(std::move(path));
}

/**
 * @brief Serializes a Shell Link into the supplied staging path.
 * @param target Absolute target path.
 * @param staged Destination inside a temporary sibling directory.
 * @return Success or an error from the COM apartment or Shell Link.
 */
ActionResult WriteShellLink(const Path& target, const Path& staged) {
    const ComApartment apartment;
    if (FAILED(apartment.initialized_) && apartment.initialized_ != RPC_E_CHANGED_MODE) {
        return ShellLinkError(apartment.initialized_);
    }
    ComPointer<IShellLinkW> link;
    HRESULT                 status = OpenShellLink(link);
    if (SUCCEEDED(status)) {
        status = link.value_->SetPath(target.c_str());
    }
    if (SUCCEEDED(status) && target.has_parent_path()) {
        status = link.value_->SetWorkingDirectory(target.parent_path().c_str());
    }
    ComPointer<IPersistFile> file;
    if (SUCCEEDED(status)) {
        status =
            link.value_->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file.value_));
    }
    if (SUCCEEDED(status)) {
        status = file.value_->Save(staged.c_str(), TRUE);
    }
    return FAILED(status) ? ActionResult(ShellLinkError(status)) : ActionResult(std::monostate{});
}

}  // namespace

/**
 * @brief Checks both the current desktop directory and the Shell Link COM service.
 * @param backend Backend with the user's desktop directory lookup.
 * @return Current desktop shortcut availability.
 */
Availability QueryNativeDesktopShortcut(const Backend& backend) {
    const auto desktop = ResolveShortcutDesktop(backend);
    if (const auto* error = std::get_if<Error>(&desktop)) {
        return ErrorAvailability(*error);
    }
    const ComApartment apartment;
    if (FAILED(apartment.initialized_) && apartment.initialized_ != RPC_E_CHANGED_MODE) {
        return ErrorAvailability(ShellLinkError(apartment.initialized_));
    }
    ComPointer<IShellLinkW> link;
    const auto              status = OpenShellLink(link);
    return FAILED(status) ? ErrorAvailability(ShellLinkError(status)) : Availability::AVAILABLE;
}

/**
 * @brief Checks whether the named desktop file can be read as a native Shell Link.
 * @param backend Backend with the user's desktop directory lookup.
 * @param name Shortcut name supplied at creation.
 * @return True for a readable Shell Link, false if absent or not a link, or a read error.
 */
Result<bool> ReadNativeDesktopShortcut(const Backend& backend, std::string_view name) {
    const auto desktop = ResolveShortcutDesktop(backend);
    if (const auto* error = std::get_if<Error>(&desktop)) {
        return *error;
    }
    const auto candidate = std::get<Path>(desktop) / ShellLinkFilename(name);
    const auto entry     = ShortcutEntryStatus(candidate);
    if (const auto* error = std::get_if<Error>(&entry)) {
        return *error;
    }
    if (!std::filesystem::is_regular_file(std::get<std::filesystem::file_status>(entry))) {
        return false;
    }
    const ComApartment apartment;
    if (FAILED(apartment.initialized_) && apartment.initialized_ != RPC_E_CHANGED_MODE) {
        return ShellLinkError(apartment.initialized_);
    }
    ComPointer<IShellLinkW> link;
    auto                    status = OpenShellLink(link);
    if (FAILED(status)) {
        return ShellLinkError(status);
    }
    ComPointer<IPersistFile> file;
    status = link.value_->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file.value_));
    if (FAILED(status)) {
        return ShellLinkError(status);
    }
    status = file.value_->Load(candidate.c_str(), STGM_READ);
    if (status == STG_E_ACCESSDENIED) {
        return Error{ErrorCode::PERMISSION_DENIED, "Windows denied access to the Shell Link"};
    }
    if (status == S_OK || status == S_FALSE || status == E_FAIL || status == STG_E_INVALIDHEADER ||
        status == STG_E_FILENOTFOUND || status == STG_E_PATHNOTFOUND ||
        status == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
        status == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) {
        return status == S_OK;
    }
    return ShellLinkError(status);
}

/**
 * @brief Creates a native .lnk file and publishes it without replacing an existing file.
 * @param backend Backend with the user's desktop directory lookup.
 * @param options Validated link name and optional target.
 * @return Created Shell Link location or its failure.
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
    const auto& directory = std::get<Path>(desktop);
    auto        staging   = XOS::Common::TemporaryDirectory::Create(directory);
    if (!staging) {
        return FileError(staging.GetError());
    }
    const auto staged      = staging.GetValue().Path() / L"shortcut.lnk";
    auto       destination = directory / ShellLinkFilename(options.name_);
    if (const auto  saved = WriteShellLink(path, staged);
        const auto* error = std::get_if<Error>(&saved)) {
        return *error;
    }
    if (!MoveFileExW(staged.c_str(), destination.c_str(), 0)) {
        const auto error = GetLastError();
        if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ||
            (error == ERROR_ACCESS_DENIED &&
             GetFileAttributesW(destination.c_str()) != INVALID_FILE_ATTRIBUTES)) {
            return DesktopShortcutFileError(std::make_error_code(std::errc::file_exists));
        }
        return FileError({static_cast<int>(error), std::system_category()});
    }
    return DesktopShortcutResult{DesktopShortcutState::CREATED, std::move(destination)};
}

}  // namespace XOS::Platform::Internal
