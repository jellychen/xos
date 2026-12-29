/**
 * @file native.cc
 * @brief Implements Windows workspace file operations.
 */

#include "../native.h"

#include "../../../../common/files/file-native.h"
#include "../../../../common/path/path.h"

#include <windows.h>

namespace XOS::Detail::WorkspaceNative {

namespace {
/**
 * @brief Capture the current Win32 failure.
 * @return System error from the calling thread.
 */
[[nodiscard]] std::error_code LastError() noexcept {
    return {static_cast<int>(GetLastError()), std::system_category()};
}

/**
 * @brief Translate a Windows timestamp to a Unix wall-clock value.
 * @param time Native count of 100 ns ticks since 1601.
 * @return Corresponding time point at second resolution.
 */
[[nodiscard]] std::chrono::system_clock::time_point ConvertTime(FILETIME time) noexcept {
    /*
     * Translate epochs after scaling to seconds.
     */
    const auto ticks = (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    return std::chrono::system_clock::from_time_t(
        static_cast<std::int64_t>(ticks / 10000000) - 11644473600LL);
}
}

/**
 * @brief Reject platform aliases and reserved names.
 * @param part Single nonempty filename.
 * @return True for an ordinary native component.
 */
bool IsValidComponent(const std::filesystem::path& part) {
    /*
     * Catch a drive change or stream selector before parsing a drive prefix.
     */
    try {
        return part.native().find(L':') == std::wstring::npos && !Common::Path::IsReserved(part);
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
}

/**
 * @brief Inspect the final entry without following links.
 * @param path Checked absolute host path.
 * @return Entry type including absence, or an error.
 * @throws std::bad_alloc If path allocation fails.
 */
Workspace::Result<std::filesystem::file_type> EntryType(const std::filesystem::path& path) {
    /*
     * Treat junctions and all other reparse points as links.
     */
    using Type            = std::filesystem::file_type;
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const auto error = LastError();
        if (error.value() == ERROR_FILE_NOT_FOUND || error.value() == ERROR_PATH_NOT_FOUND) {
            return Workspace::Result<Type>::Success(Type::not_found);
        }
        return Workspace::Result<Type>::Failure(error);
    }
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        return Workspace::Result<Type>::Success(Type::symlink);
    }
    return Workspace::Result<Type>::Success(
        (attributes & FILE_ATTRIBUTE_DIRECTORY) ? Type::directory : Type::regular);
}

/**
 * @brief Populate optional host attributes.
 * @param path Checked absolute host path.
 * @param info Metadata to augment where supported.
 */
void ReadAttributes(const std::filesystem::path& path, WorkspaceFileInfo& info) noexcept {
    /*
     * Query metadata without requesting access to contents or traversing a reparse point.
     */
    const auto file = CreateFileW(
        path.c_str(),
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    BY_HANDLE_FILE_INFORMATION data{};
    if (GetFileInformationByHandle(file, &data)) {
        info.file_id_ =
            (static_cast<std::uint64_t>(data.nFileIndexHigh) << 32) | data.nFileIndexLow;
        info.volume_id_     = data.dwVolumeSerialNumber;
        info.hidden_        = info.hidden_ || (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0;
        info.creation_time_ = ConvertTime(data.ftCreationTime);
        info.access_time_   = ConvertTime(data.ftLastAccessTime);
    }
    FILE_STANDARD_INFO storage{};
    if (GetFileInformationByHandleEx(file, FileStandardInfo, &storage, sizeof(storage))) {
        info.allocated_size_ = storage.AllocationSize.QuadPart;
    }
    CloseHandle(file);
}

/**
 * @brief Rename within a filesystem.
 * @param source Checked original name.
 * @param destination Checked new name.
 * @param replace Permit an occupied destination when true.
 * @return Empty status or a rename error.
 * @throws std::bad_alloc If path allocation fails.
 */
std::error_code Rename(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    bool                         replace) {
    if (replace) {
        return Common::Detail::ReplaceFileByRename(source, destination);
    }
    return MoveFileExW(source.c_str(), destination.c_str(), 0) ? std::error_code{} : LastError();
}

}
