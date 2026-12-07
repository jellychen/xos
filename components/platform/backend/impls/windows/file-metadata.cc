/**
 * @file file-metadata.cc
 * @brief Captures observable Windows file identities and metadata.
 */

#include "../../files/file-snapshot.h"
#include "handle.h"

namespace XOS::Platform::Internal {
namespace {

namespace fs = std::filesystem;

/**
 * @brief Joins the Windows high and low halves used for file times, sizes and identifiers.
 * @param high Most significant 32 bits.
 * @param low Least significant 32 bits.
 * @return The full native value.
 */
std::uint64_t JoinParts(DWORD high, DWORD low) {
    return (std::uint64_t{high} << 32) | low;
}

/**
 * @brief Stores regular-file metadata in the format shared by both Windows query paths.
 * @param entry Existing path metadata to supplement.
 * @param modified Last-write time in native Windows ticks.
 * @param high Most significant byte-count bits.
 * @param low Least significant byte-count bits.
 */
void SetFileAttributes(FileEntry& entry, const FILETIME& modified, DWORD high, DWORD low) {
    if (entry.type_ == fs::file_type::regular) {
        entry.modified_ = {modified.dwHighDateTime, modified.dwLowDateTime};
        entry.size_     = JoinParts(high, low);
    }
}

}  // namespace

/**
 * @brief Captures metadata and, when available, identity through a read-attributes handle.
 * @param path Absolute path under observation.
 * @param error Receives any failure that prevents the path from being observed.
 * @return Entry metadata or an empty optional if the path could not be read.
 */
std::optional<FileEntry> ReadFileMetadata(const fs::path& path, std::error_code& error) {
    const auto status = fs::symlink_status(path, error);
    if (error || !fs::exists(status)) {
        return std::nullopt;
    }
    FileEntry entry{status.type(), status.permissions()};

    // Prefer metadata from one handle so identity, size and write time describe the same object.
    const Handle handle(CreateFileW(
        path.c_str(),
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr));
    if (handle.value_ != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileInformationByHandle(handle.value_, &info)) {
            if (const auto fileIndex = JoinParts(info.nFileIndexHigh, info.nFileIndexLow)) {
                entry.identity_ =
                    std::array<std::uintmax_t, 2>{info.dwVolumeSerialNumber, fileIndex};
            }
            SetFileAttributes(entry, info.ftLastWriteTime, info.nFileSizeHigh, info.nFileSizeLow);
            FILE_BASIC_INFO basic{};
            if (!fs::is_directory(status) &&
                GetFileInformationByHandleEx(handle.value_, FileBasicInfo, &basic, sizeof(basic)) &&
                basic.ChangeTime.QuadPart != 0) {
                entry.changed_ = std::array<std::intmax_t, 2>{basic.ChangeTime.QuadPart, 0};
            }
            return entry;
        }
    }

    // Directory enumeration can expose metadata even when opening an attribute handle is denied.
    if (fs::is_regular_file(status)) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
            error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
            return std::nullopt;
        }
        SetFileAttributes(entry, data.ftLastWriteTime, data.nFileSizeHigh, data.nFileSizeLow);
    }
    return entry;
}

}  // namespace XOS::Platform::Internal
