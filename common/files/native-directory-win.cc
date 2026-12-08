/**
 * @file native-directory-win.cc
 * @brief Enumerates Windows directory handles and opens children relative to their parent.
 */

#include "native-directory.h"

#ifdef _WIN32

#include "../functional/scope-exit.h"

#include <array>
#include <bit>
#include <cstddef>
#include <limits>
#include <utility>
#include <windows.h>
#include <shlwapi.h>
#include <winternl.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Close-on-exec Windows handles use null security attributes and broad sharing rights.
 */
constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

/**
 * @brief NT open options for a synchronous directory handle that does not resolve a reparse point.
 */
constexpr ULONG kDirectoryFile    = 0x00000001;
constexpr ULONG kSynchronous      = 0x00000020;
constexpr ULONG kOpenReparsePoint = 0x00200000;

/**
 * @brief Convert an error using portable conditions for common directory failures.
 * @param error Win32 error code.
 * @return Portable condition where defined, or the original Win32 error.
 */
std::error_code DirectoryError(DWORD error) noexcept {
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return std::make_error_code(std::errc::no_such_file_or_directory);
    case ERROR_DIRECTORY:      return std::make_error_code(std::errc::not_a_directory);
    case ERROR_ACCESS_DENIED:  return std::make_error_code(std::errc::permission_denied);
    case ERROR_INVALID_FUNCTION:
    case ERROR_NOT_SUPPORTED:
    case ERROR_CALL_NOT_IMPLEMENTED:
        return std::make_error_code(std::errc::operation_not_supported);
    default: return {static_cast<int>(error), std::system_category()};
    }
}

/**
 * @brief Translate NT errors returned by a handle-relative open.
 * @param status Failed NT status code.
 * @return Corresponding Win32 or portable error.
 */
std::error_code TranslateStatus(NTSTATUS status) noexcept {
    using Translate             = ULONG(NTAPI*)(NTSTATUS);
    static const auto translate = std::bit_cast<Translate>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlNtStatusToDosError"));
    return translate ? DirectoryError(translate(status))
                     : std::make_error_code(std::errc::io_error);
}

/**
 * @brief Inspect a newly opened handle before using it as a directory cursor.
 * @param handle Borrowed newly opened Win32 handle.
 * @param allowReparse Whether this handle is the explicitly supplied root.
 * @return Error for invalid handles, non-directories or unresolved reparse points.
 */
std::error_code CheckDirectory(HANDLE handle, bool allowReparse) noexcept {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) {
        return DirectoryError(GetLastError());
    }
    if (!allowReparse && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return std::make_error_code(std::errc::too_many_symbolic_link_levels);
    }
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return std::make_error_code(std::errc::not_a_directory);
    }
    return {};
}

}  // namespace

/**
 * @brief Owns a Windows directory handle and a batch of native enumeration records.
 */
struct NativeDirectory::Cursor {
    /**
     * @brief Close the native directory handle.
     */
    ~Cursor() {
        CloseHandle(handle_);
    }

    /**
     * @brief Open directory handle anchoring enumeration and descendant opens.
     */
    HANDLE handle_;

    /**
     * @brief Aligned storage for a batch of variable-length records returned by the OS.
     */
    alignas(FILE_ID_BOTH_DIR_INFO) std::array<std::byte, 16 * 1024> buffer_;

    /**
     * @brief Byte index of the current directory record within the native batch.
     */
    std::size_t current_ = 0;

    /**
     * @brief Byte index of the next record. The buffer size marks a batch that needs refilling.
     */
    std::size_t next_ = buffer_.size();

    /**
     * @brief Restore the length-delimited name to a terminated string for native glob matching.
     */
    mutable std::wstring match_name_;
};

/**
 * @brief Adopt a Windows cursor with an open directory handle.
 * @param cursor Owned native state.
 */
NativeDirectory::NativeDirectory(std::unique_ptr<Cursor> cursor) noexcept
    : cursor_(std::move(cursor)) {
}

/**
 * @brief Transfer the directory cursor and buffered records.
 * @param other Cursor to consume.
 */
NativeDirectory::NativeDirectory(NativeDirectory&& other) noexcept = default;

/**
 * @brief Close the directory handle if it is still owned here.
 */
NativeDirectory::~NativeDirectory() = default;

/**
 * @brief Adopt the validated Windows handle and close it if allocation throws.
 * @param handle Owned directory handle.
 * @return Owning native cursor.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::Adopt(void* handle) {
    ScopeExit closeOnFailure([handle]() noexcept { CloseHandle(handle); });
    auto      cursor = std::make_unique<Cursor>();
    cursor->handle_  = handle;
    closeOnFailure.Release();
    return Result<NativeDirectory, std::error_code>::Success(NativeDirectory(std::move(cursor)));
}

/**
 * @brief Open the user-selected root with Win32 path resolution.
 * @param path Valid native root path.
 * @return Native directory cursor or its open error.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::OpenRoot(
    const std::filesystem::path& path) {
    using Opened      = Result<NativeDirectory, std::error_code>;
    const auto handle = CreateFileW(
        path.c_str(),
        FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
        kShare,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return Opened::Failure(DirectoryError(GetLastError()));
    }
    if (const auto error = CheckDirectory(handle, true)) {
        CloseHandle(handle);
        return Opened::Failure(error);
    }
    return Adopt(handle);
}

/**
 * @brief Resolve just the current directory component using the open parent as the NT root.
 * @return Child directory cursor or the native error, with unresolved reparse points rejected.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::OpenChild() const {
    using Opened = Result<NativeDirectory, std::error_code>;
    using OpenRelative =
        NTSTATUS(NTAPI*)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, ULONG, ULONG);
    static const auto openRelative =
        std::bit_cast<OpenRelative>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtOpenFile"));
    if (!openRelative) {
        return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto name = CurrentName();
    if (name.size() > std::numeric_limits<USHORT>::max() / sizeof(wchar_t) ||
        name.find_first_of(L"\\/:") != NameView::npos || name.find(L'\0') != NameView::npos) {
        return Opened::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto        bytes = static_cast<USHORT>(name.size() * sizeof(wchar_t));
    UNICODE_STRING    component{bytes, bytes, const_cast<wchar_t*>(name.data())};
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length        = sizeof(attributes);
    attributes.RootDirectory = cursor_->handle_;
    attributes.ObjectName    = &component;
    // Preserve the exact spelling returned by the cursor for case-sensitive directories.
    IO_STATUS_BLOCK io{};
    HANDLE          handle = nullptr;
    const auto      status = openRelative(
        &handle,
        FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
        &attributes,
        &io,
        kShare,
        kDirectoryFile | kSynchronous | kOpenReparsePoint);
    if (status < 0) {
        return Opened::Failure(TranslateStatus(status));
    }
    if (const auto error = CheckDirectory(handle, false)) {
        CloseHandle(handle);
        return Opened::Failure(error);
    }
    return Adopt(handle);
}

/**
 * @brief Read the next record, refilling the batch with the open directory handle as needed.
 * @return True for a record, false at EOF, or a native enumeration error.
 */
Result<bool, std::error_code> NativeDirectory::Advance() noexcept {
    using EntryState    = Result<bool, std::error_code>;
    auto&      cursor   = *cursor_;
    const auto capacity = cursor.buffer_.size();
    if (cursor.next_ == capacity) {
        if (!GetFileInformationByHandleEx(
                cursor.handle_,
                FileIdBothDirectoryInfo,
                cursor.buffer_.data(),
                static_cast<DWORD>(capacity))) {
            const auto error = GetLastError();
            if (error == ERROR_NO_MORE_FILES || error == ERROR_FILE_NOT_FOUND) {
                return EntryState::Success(false);
            }
            return EntryState::Failure(DirectoryError(error));
        }
        cursor.next_ = 0;
    }

    constexpr auto kNameOffset = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
    const auto     remaining   = capacity - cursor.next_;
    const auto*    record =
        reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(cursor.buffer_.data() + cursor.next_);
    const auto length = record->FileNameLength;
    const auto step   = record->NextEntryOffset;
    if (length == 0 || length % sizeof(wchar_t) != 0 || length > remaining - kNameOffset ||
        (step && (step < kNameOffset + length || step > remaining - kNameOffset ||
                  step % alignof(FILE_ID_BOTH_DIR_INFO) != 0))) {
        return EntryState::Failure(std::make_error_code(std::errc::io_error));
    }
    cursor.current_ = cursor.next_;
    cursor.next_    = step ? cursor.current_ + step : capacity;
    return EntryState::Success(true);
}

/**
 * @brief Borrow the current name using the native length instead of looking for a terminator.
 * @return Borrowed filename valid until the directory next advances.
 */
NativeDirectory::NameView NativeDirectory::CurrentName() const noexcept {
    const auto* bytes  = cursor_->buffer_.data() + cursor_->current_;
    const auto* record = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(bytes);
    const auto* name =
        reinterpret_cast<const wchar_t*>(bytes + offsetof(FILE_ID_BOTH_DIR_INFO, FileName));
    return {name, record->FileNameLength / sizeof(wchar_t)};
}

/**
 * @brief Convert the cached native directory record to portable entry metadata.
 * @return Snapshot with an empty display path.
 */
Result<FileEntry, std::error_code> NativeDirectory::ReadInfo() const noexcept {
    const auto* record =
        reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(cursor_->buffer_.data() + cursor_->current_);
    FileEntry entry;
    if ((record->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        entry.type_ = FileEntryType::LINK;
    } else if ((record->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        entry.type_ = FileEntryType::DIRECTORY;
    } else if ((record->FileAttributes & FILE_ATTRIBUTE_DEVICE) != 0) {
        entry.type_ = FileEntryType::OTHER;
    } else {
        entry.type_ = FileEntryType::FILE;
        if (record->EndOfFile.QuadPart >= 0) {
            entry.size_ = static_cast<std::uintmax_t>(record->EndOfFile.QuadPart);
        }
    }
    // Native times count 100 ns units from 1601. A zero timestamp is unavailable.
    if (record->LastWriteTime.QuadPart > 0) {
        constexpr std::int64_t kUnixEpochMs = 11644473600000;
        const auto             milliseconds = record->LastWriteTime.QuadPart / 10000 - kUnixEpochMs;
        entry.modified_                     = SystemTime(std::chrono::milliseconds(milliseconds));
    }
    return Result<FileEntry, std::error_code>::Success(std::move(entry));
}

/**
 * @brief Use the native Windows filename matcher on the current record.
 * @param pattern Terminated glob with no directory separators.
 * @return True for matching filenames.
 */
bool NativeDirectory::Matches(const std::filesystem::path::string_type& pattern) const {
    cursor_->match_name_.assign(CurrentName());
    return PathMatchSpecW(cursor_->match_name_.c_str(), pattern.c_str()) != FALSE;
}

}  // namespace XOS::Common::Detail

#endif
