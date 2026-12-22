/**
 * @file region.cc
 * @brief Implement WINDOWS mapping and port lifetime management.
 */

#include "../target.h"

#if defined(XOS_SME_WINDOWS)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../region.h"

#include <windows.h>

namespace XOS::Sme::Detail {

namespace {

/**
 * @brief Preserve a native operation failure.
 * @return Last Win32 error.
 */
std::error_code LastError() noexcept {
    return {static_cast<int>(GetLastError()), std::system_category()};
}

/**
 * @brief Lock one administrative or port byte. Mapped memory remains independently usable.
 * @param file Backing handle.
 * @param offset Zero for administration, port index plus one otherwise.
 * @return True on exclusive acquisition.
 */
bool Acquire(HANDLE file, DWORD offset) noexcept {
    OVERLAPPED position{};
    position.Offset   = offset;
    const DWORD flags = LOCKFILE_EXCLUSIVE_LOCK | (offset ? LOCKFILE_FAIL_IMMEDIATELY : 0);
    return LockFileEx(file, flags, 0, 1, 0, &position) != 0;
}

/**
 * @brief Release one owned byte lock.
 * @param file Backing handle.
 * @param offset Administrative or port byte.
 */
void Release(HANDLE file, DWORD offset) noexcept {
    OVERLAPPED position{};
    position.Offset = offset;
    UnlockFileEx(file, 0, 1, 0, &position);
}

}  // namespace

/**
 * @brief Release native resources including any remaining locks.
 */
Region::~Region() {
    if (data_) {
        UnmapViewOfFile(data_);
    }
    if (event_) {
        CloseHandle(event_);
    }
    if (file_) {
        CloseHandle(file_);
    }
}

/**
 * @brief Locate the private service namespace shared by open and discovery.
 * @param directory Optional application-owned base directory.
 * @return Absolute native directory or a permission or filesystem error.
 * @throws std::bad_alloc If the path cannot be allocated.
 */
Result<std::filesystem::path> Region::Directory(const std::string& directory) {
    /*
     * Explicit paths use UTF-8 independently of the process ANSI code page.
     */
    std::error_code       error;
    std::filesystem::path root;
    if (directory.empty()) {
        root = std::filesystem::temp_directory_path(error);
    } else {
        if (directory.find('\0') != std::string::npos) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        // Reject invalid UTF-8 instead of replacing bytes or throwing from fs::path.
        const int count = MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, directory.c_str(), -1, nullptr, 0);
        if (!count) {
            return LastError();
        }
        std::wstring wide(count, L'\0');
        if (!MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, directory.c_str(), -1, wide.data(), count)) {
            return LastError();
        }
        wide.pop_back();
        root = std::move(wide);
    }
    if (error) {
        return error;
    }
    root = std::filesystem::absolute(root, error);
    if (error) {
        return error;
    }
    root /= L"xos-sme";
    std::filesystem::create_directory(root, error);
    if (error) {
        return error;
    }
    return std::move(root);
}

/**
 * @brief Open a private backing object and acquire its administrative lock.
 * @param directory Existing private parent, or empty to select the local default.
 * @param leaf Encoded service name.
 * @param create Allow creating a missing service.
 * @return Native status or success with the administrative lock held.
 * @throws std::bad_alloc If path construction fails.
 */
std::error_code Region::Open(const std::string& directory, const std::string& leaf, bool create) {
    auto parent = Directory(directory);
    if (!parent) {
        return parent.GetError();
    }
    const auto& root = parent.GetValue();
    path_            = root / leaf;

    /*
     * Last-close deletion may race an opener. Retry only while the name is retiring.
     */
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        HANDLE file = CreateFileW(
            path_.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            create ? OPEN_ALWAYS : OPEN_EXISTING,
            FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            const auto status = LastError();
            if (status.value() == ERROR_ACCESS_DENIED && attempt < 63) {
                Sleep(1);
                continue;
            }
            if (status.value() == ERROR_FILE_NOT_FOUND) {
                return std::make_error_code(std::errc::no_such_file_or_directory);
            }
            return status;
        }
        file_ = file;
        if (auto status = Lock()) {
            return status;
        }
        FILE_STANDARD_INFO      info{};
        FILE_ATTRIBUTE_TAG_INFO attributes{};
        if (!GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof(info)) ||
            !GetFileInformationByHandleEx(
                file, FileAttributeTagInfo, &attributes, sizeof(attributes))) {
            return LastError();
        }
        if (info.DeletePending) {
            CloseHandle(file_);
            file_ = nullptr;
            continue;
        }
        if (info.NumberOfLinks != 1 || (attributes.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            return std::make_error_code(std::errc::permission_denied);
        }

        /*
         * A filesystem ID is independent of path spelling and distinguishes replacements.
         */
        BY_HANDLE_FILE_INFORMATION identity{};
        if (!GetFileInformationByHandle(file, &identity)) {
            return LastError();
        }
        const auto signal = L"Local\\XOS-SME-" + std::to_wstring(identity.dwVolumeSerialNumber) +
                            L"-" + std::to_wstring(identity.nFileIndexHigh) + L"-" +
                            std::to_wstring(identity.nFileIndexLow);
        event_ = CreateEventW(nullptr, TRUE, FALSE, signal.c_str());
        if (!event_) {
            return LastError();
        }
        length_ = static_cast<std::uint64_t>(info.EndOfFile.QuadPart);
        return {};
    }
    return std::make_error_code(std::errc::device_or_resource_busy);
}

/**
 * @brief Map the complete service or a control prefix while locked.
 * @param length Byte extent, including control storage.
 * @param initialize Reserve and resize an unused service.
 * @return An error or success with the new mapping installed.
 */
std::error_code Region::Map(std::size_t length, bool initialize) noexcept {
    if (data_) {
        UnmapViewOfFile(data_);
        data_ = nullptr;
    }
    if (initialize) {
        LARGE_INTEGER size{};
        size.QuadPart = static_cast<LONGLONG>(length);
        if (!SetFilePointerEx(file_, size, nullptr, FILE_BEGIN) || !SetEndOfFile(file_)) {
            return LastError();
        }
        length_ = length;
    }
    HANDLE mapping = CreateFileMappingW(file_, nullptr, PAGE_READWRITE, 0, 0, nullptr);
    if (!mapping) {
        return LastError();
    }
    data_             = MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, length);
    const auto status = data_ ? std::error_code{} : LastError();
    CloseHandle(mapping);
    return status;
}

/**
 * @brief Serialize service admission and recovery across processes.
 * @return Native lock status.
 */
std::error_code Region::Lock() noexcept {
    return Acquire(file_, 0) ? std::error_code{} : LastError();
}

/**
 * @brief End an administrative transaction.
 */
void Region::Unlock() noexcept {
    Release(file_, 0);
}

/**
 * @brief Check a kernel lease while administratively locked.
 * @param index Port index to query.
 * @return True if held or liveness cannot safely be determined.
 */
bool Region::IsAlive(std::uint32_t index) const noexcept {
    if (!Acquire(file_, index + 1)) {
        return true;
    }
    Release(file_, index + 1);
    return false;
}

/**
 * @brief Reserve a crash-released lease while administratively locked.
 * @param index Vacant port index.
 * @return Kernel lease status.
 */
std::error_code Region::Claim(std::uint32_t index) noexcept {
    return Acquire(file_, index + 1) ? std::error_code{} : LastError();
}

/**
 * @brief Remove a retired port lease under the administrative lock.
 * @param index Retired port index.
 */
void Region::Drop(std::uint32_t index) noexcept {
    Release(file_, index + 1);
}

/**
 * @brief Retire an unoccupied service name while administratively locked.
 */
void Region::Remove() noexcept {
    if (data_) {
        UnmapViewOfFile(data_);
        data_ = nullptr;
    }
    DeleteFileW(path_.c_str());
}

}  // namespace XOS::Sme::Detail
#endif
