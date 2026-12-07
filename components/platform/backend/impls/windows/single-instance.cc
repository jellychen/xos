/**
 * @file single-instance.cc
 * @brief Acquires an exclusive Windows lock file for the current application.
 */

#include "status-error.h"
#include "handle.h"
#include "../../process-native.h"

namespace XOS::Platform::Internal {

/**
 * @brief Opens the application lock file with exclusive sharing for the lifetime of the handle.
 * @param path Absolute lock file path under the application data directory.
 * @return Owning file handle, a conflict, or a Windows file error.
 */
Result<std::shared_ptr<void>> LockNativeApplication(const std::filesystem::path& path) {
    auto owner    = std::make_shared<Handle>();
    owner->value_ = CreateFileW(
        path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (owner->value_ == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) {
            return Error{ErrorCode::CONFLICT, "Another application instance holds the lock"};
        }
        return WindowsStatusError(error);
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(owner->value_, &info)) {
        return WindowsStatusError(GetLastError());
    }
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        info.nNumberOfLinks != 1) {
        return Error{ErrorCode::PERMISSION_DENIED, "The application lock requires a regular file"};
    }
    return std::shared_ptr<void>(std::move(owner));
}

}  // namespace XOS::Platform::Internal
