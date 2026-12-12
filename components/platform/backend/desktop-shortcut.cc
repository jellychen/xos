/**
 * @file desktop-shortcut.cc
 * @brief Validates desktop shortcut requests before dispatching to the native backend.
 */

#include "desktop-shortcut-internal.h"
#include "backend-internal.h"
#include "common/files/util.h"

#include <algorithm>

namespace XOS::Platform {
namespace {

/**
 * @brief Validates a visible basename that is safe on all supported filesystems.
 * @param name UTF-8 name supplied by the caller.
 * @return True when the name fits a single portable desktop entry.
 */
bool ValidShortcutName(std::string_view name) {
    if (name.empty() || name.size() > 240 || name.front() == '.' || name.front() == ' ' ||
        name.back() == '.' || name.back() == ' ' || !Internal::ValidNativeText(name) ||
        name.find_first_of("/\\:*?\"<>|") != name.npos ||
        std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; })) {
        return false;
    }
    auto       stem = name.substr(0, name.find('.'));
    const auto last = stem.find_last_not_of(' ');
    stem            = stem.substr(0, last + 1);
    std::string upper(stem);
    std::transform(upper.begin(), upper.end(), upper.begin(), [](char c) {
        return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    });
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" || upper == "CONIN$" ||
        upper == "CONOUT$") {
        return false;
    }
    if (upper.starts_with("COM") || upper.starts_with("LPT")) {
        const std::string_view suffix = std::string_view(upper).substr(3);
        return !(suffix.size() == 1 && suffix.front() >= '0' && suffix.front() <= '9') &&
               suffix != "\xC2\xB9" && suffix != "\xC2\xB2" && suffix != "\xC2\xB3";
    }
    return true;
}

}  // namespace

/**
 * @brief Validates a portable launch shortcut request and calls the native provider.
 * @param options Requested desktop name and optional local target.
 * @return Created file, accepted launcher request, or a portable error.
 */
Result<DesktopShortcutResult> Backend::CreateDesktopShortcut(
    const DesktopShortcutOptions& options) const {
    if (!ValidShortcutName(options.name_)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A valid desktop shortcut name is required"};
    }
    if (!options.target_.empty() && (!Internal::IsAbsolutePath(options.target_) ||
                                     !XOS::Common::IsValidFilePath(options.target_))) {
        return Error{ErrorCode::INVALID_ARGUMENT, "The shortcut target must be an absolute path"};
    }
#if defined(NXR_PLATFORM_HAS_DESKTOP_SHORTCUT)
    return Internal::InvokeNative(Internal::CreateNativeDesktopShortcut, *this, options);
#else
    return Internal::Unsupported();
#endif
}

/**
 * @brief Validates and dispatches a query for the named shortcut.
 * @param name Portable shortcut name.
 * @param completion Receives the query result if the request is accepted.
 * @return Acceptance or a portable request error.
 */
ActionResult Backend::HasDesktopShortcut(
    std::string_view                name,
    DesktopShortcutPresenceCallback completion) const {
    if (!ValidShortcutName(name) || !completion) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "A valid shortcut name and completion are required"};
    }
#if defined(NXR_PLATFORM_HAS_ASYNC_DESKTOP_SHORTCUT_QUERY)
    return Internal::InvokeNative(
        Internal::RequestNativeDesktopShortcutPresence, name, std::move(completion));
#elif defined(NXR_PLATFORM_HAS_DESKTOP_SHORTCUT)
    auto result = Internal::InvokeNative(Internal::ReadNativeDesktopShortcut, *this, name);
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    Internal::CompleteDesktopShortcutPresence(completion, std::move(result));
    return std::monostate{};
#else
    return Internal::Unsupported();
#endif
}

namespace Internal {

/**
 * @brief Delivers the result once without unwinding through a native callback boundary.
 * @param completion Callback to consume.
 * @param result Completed lookup result.
 */
void CompleteDesktopShortcutPresence(
    DesktopShortcutPresenceCallback& completion,
    Result<bool>                     result) noexcept {
    if (auto callback = std::exchange(completion, {})) {
#if defined(__cpp_exceptions)
        try {
            callback(std::move(result));
        } catch (...) {
            // Exceptions from application code cannot propagate through a native callback.
        }
#else
        callback(std::move(result));
#endif
    }
}

#if defined(NXR_PLATFORM_HAS_DESKTOP_SHORTCUT) && \
    !defined(NXR_PLATFORM_HAS_ASYNC_DESKTOP_SHORTCUT_QUERY) && !defined(__ANDROID__)
/**
 * @brief Reports the desktop lookup service availability for file-based shortcuts.
 * @param backend Backend that supplies the desktop location.
 * @return Current desktop provider availability.
 */
Availability QueryNativeDesktopShortcutPresence(const Backend& backend) {
    return QueryNativeDesktopShortcut(backend);
}

/**
 * @brief Reads the candidate type while preserving broken shortcut links.
 * @param path Candidate desktop entry.
 * @return Native status or a filesystem error.
 */
Result<std::filesystem::file_status> ShortcutEntryStatus(const std::filesystem::path& path) {
    std::error_code error;
    const auto      status = std::filesystem::symlink_status(path, error);
    if (error && error != std::errc::no_such_file_or_directory) {
        return FileError(error);
    }
    return status;
}

/**
 * @brief Resolves the desktop folder and verifies that it exists.
 * @param backend Backend that supplies the desktop directory.
 * @return Desktop location or a native availability or access error.
 */
Result<std::filesystem::path> ResolveShortcutDesktop(const Backend& backend) {
    auto directory = backend.GetDirectory(Directory::DESKTOP);
    if (const auto* failure = std::get_if<Error>(&directory)) {
        return *failure;
    }
    const auto& path = std::get<std::filesystem::path>(directory);
    if (!path.is_absolute() || !XOS::Common::IsValidFilePath(path)) {
        return Unavailable("The system did not provide a valid desktop directory");
    }
    std::error_code error;
    if (!std::filesystem::is_directory(path, error)) {
        return error ? FileError(error) : Unavailable("The desktop directory is unavailable");
    }
    return directory;
}

/**
 * @brief Resolves the target type before the system creates an entry for it.
 * @param target Absolute local target path.
 * @return Regular file or directory status, or the reason it cannot be linked.
 */
Result<std::filesystem::file_status> CheckShortcutTarget(const std::filesystem::path& target) {
    std::error_code error;
    const auto      status = std::filesystem::status(target, error);
    if (error) {
        return FileError(error);
    }
    if (!std::filesystem::is_regular_file(status) && !std::filesystem::is_directory(status)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "The shortcut target is not a file or directory"};
    }
    return status;
}
#endif

/**
 * @brief Recognizes a preexisting entry as a conflict.
 * @param error Publication failure reported by the system.
 * @return Portable code and diagnostic for the failure.
 */
Error DesktopShortcutFileError(const std::error_code& error) {
    if (error == std::errc::file_exists) {
        return {ErrorCode::CONFLICT, "A desktop shortcut entry with this name already exists"};
    }
    if (error == std::errc::read_only_file_system) {
        return {ErrorCode::PERMISSION_DENIED, error.message()};
    }
    return FileError(error);
}

}  // namespace Internal
}  // namespace XOS::Platform
