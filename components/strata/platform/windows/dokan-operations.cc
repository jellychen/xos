/**
 * @file dokan-operations.cc
 * @brief Dokany callbacks for direct, descriptor-based access to a Strata workspace.
 */

#include "dokan-mount.h"

#ifdef STRATA_HAS_DOKAN

#include <algorithm>
#include <cerrno>
#include <cwchar>
#include <string_view>

namespace XOS::Strata::Platform {
namespace {

/**
 * @brief Translate the engine's last errno without leaking host exceptions to Dokany.
 * @return Equivalent NT status.
 */
NTSTATUS Failure() {
    switch (errno) {
    case ENOENT:       return STATUS_OBJECT_NAME_NOT_FOUND;
    case EEXIST:       return STATUS_OBJECT_NAME_COLLISION;
    case ENOTDIR:      return STATUS_NOT_A_DIRECTORY;
    case EISDIR:       return STATUS_FILE_IS_A_DIRECTORY;
    case ENOTEMPTY:    return STATUS_DIRECTORY_NOT_EMPTY;
    case EBADF:        return STATUS_INVALID_HANDLE;
    case ENOSPC:       return STATUS_DISK_FULL;
    case EROFS:        return STATUS_MEDIA_WRITE_PROTECTED;
    case EXDEV:        return STATUS_NOT_SAME_DEVICE;
    case EBUSY:        return STATUS_SHARING_VIOLATION;
    case EACCES:
    case EPERM:        return STATUS_ACCESS_DENIED;
    case EINVAL:       return STATUS_INVALID_PARAMETER;
    case EFBIG:        return STATUS_FILE_TOO_LARGE;
    case ENAMETOOLONG: return STATUS_NAME_TOO_LONG;
    case ENOMEM:       return STATUS_INSUFFICIENT_RESOURCES;
    case ENOTSUP:      return STATUS_NOT_SUPPORTED;
    default:           return STATUS_IO_DEVICE_ERROR;
    }
}

/**
 * @brief Convert one absolute UTF-16 request into a canonical volume path.
 * @param name Kernel path relative to the mounted drive.
 * @param path Receives the slash-separated UTF-8 name.
 * @return True for valid names without traversal or alternate data streams.
 */
bool Path(LPCWSTR name, std::string& path) {
    if (!name || name[0] != L'\\') {
        return false;
    }
    const int count =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, nullptr, 0, nullptr, nullptr);
    if (count < 2 || count > 4097) {
        return false;
    }

    path.resize(count);
    if (!WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, path.data(), count, nullptr, nullptr)) {
        return false;
    }
    path.pop_back();
    if (path.find_first_of(":/") != path.npos) {
        return false;
    }
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.size() > 1 && path.back() == '/') {
        path.pop_back();
    }

    const std::string_view view(path);
    for (std::size_t start = 1; start < view.size();) {
        const auto end  = view.find('/', start);
        const auto part = view.substr(start, end - start);
        if (part.empty() || part.size() > 255 || part == "." || part == "..") {
            return false;
        }
        if (end == view.npos) {
            break;
        }
        start = end + 1;
    }
    return true;
}

/**
 * @brief Fetch the descriptor stored on a successful create, including after cleanup.
 * @param info Current driver request.
 * @return Private descriptor, or minus one when no handle is available.
 */
int Descriptor(PDOKAN_FILE_INFO info) {
    return info->Context ? static_cast<int>(info->Context) : -1;
}

/**
 * @brief Open or create a file or directory using kernel dispositions.
 * @param name Absolute driver path.
 * @param access Requested kernel access mask.
 * @param action Kernel create disposition.
 * @param flags File type constraints.
 * @param info Receives the descriptor and actual object type.
 * @return NT status including the existing-object signal required by Dokany.
 */
NTSTATUS DOKAN_CALLBACK Open(
    LPCWSTR name,
    PDOKAN_IO_SECURITY_CONTEXT,
    ACCESS_MASK access,
    ULONG,
    ULONG,
    ULONG            action,
    ULONG            flags,
    PDOKAN_FILE_INFO info) {
    std::string path;
    if (!Path(name, path)) {
        return STATUS_OBJECT_NAME_INVALID;
    }
    bool       directory = info->IsDirectory || (flags & FILE_DIRECTORY_FILE);
    bool       existed   = false;
    const bool writable  = (access & (FILE_WRITE_DATA | FILE_APPEND_DATA | GENERIC_WRITE |
                                      GENERIC_ALL | MAXIMUM_ALLOWED)) != 0;
    const int  fd        = Context(info).drive_.Open(
        path,
        static_cast<Disposition>(action),
        writable,
        flags & FILE_NON_DIRECTORY_FILE,
        directory,
        existed);
    if (fd < 0) {
        return Failure();
    }
    info->Context     = static_cast<ULONG64>(fd);
    info->IsDirectory = directory;
    if (existed &&
        (action == FILE_OPEN_IF || action == FILE_OVERWRITE_IF || action == FILE_SUPERSEDE)) {
        return STATUS_OBJECT_NAME_COLLISION;
    }
    return STATUS_SUCCESS;
}

/**
 * @brief Delete by current identity and retain descriptors for late paging I/O.
 * @param info Per-handle state and final delete disposition.
 */
void DOKAN_CALLBACK Cleanup(LPCWSTR, PDOKAN_FILE_INFO info) {
    auto& drive = Context(info).drive_;
    if (info->Context && info->DeletePending &&
        drive.Remove(Descriptor(info), info->IsDirectory, true) < 0) {
        drive.Record(errno);
    }
}

/**
 * @brief Release the descriptor once the driver has finished all I/O.
 * @param info Per-handle state.
 */
void DOKAN_CALLBACK Close(LPCWSTR, PDOKAN_FILE_INFO info) {
    auto& drive = Context(info).drive_;
    if (info->Context && drive.volume_.Close(Descriptor(info)) < 0) {
        drive.Record(errno);
    }
    info->Context = 0;
}

/**
 * @brief Serve a positioned read without moving a shared cursor.
 * @param buffer Destination bytes.
 * @param count Maximum length.
 * @param done Receives the actual byte count including zero at EOF.
 * @param offset Logical read position.
 * @param info Open handle.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK
Read(LPCWSTR, LPVOID buffer, DWORD count, LPDWORD done, LONGLONG offset, PDOKAN_FILE_INFO info) {
    *done            = 0;
    const auto bytes = Context(info).drive_.volume_.Pread(Descriptor(info), buffer, count, offset);
    if (bytes < 0) {
        return Failure();
    }
    *done = static_cast<DWORD>(bytes);
    return STATUS_SUCCESS;
}

/**
 * @brief Write through to the volume without a local mirror.
 * @param buffer Borrowed source bytes.
 * @param count Requested length.
 * @param done Receives the actual byte count.
 * @param offset Logical write position.
 * @param info Handle and append or paging flags.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK
Write(LPCWSTR, LPCVOID buffer, DWORD count, LPDWORD done, LONGLONG offset, PDOKAN_FILE_INFO info) {
    *done            = 0;
    const auto bytes = Context(info).drive_.Write(
        Descriptor(info), buffer, count, offset, info->WriteToEndOfFile, info->PagingIo);
    if (bytes < 0) {
        return Failure();
    }
    *done = static_cast<DWORD>(bytes);
    return STATUS_SUCCESS;
}

/**
 * @brief Honor explicit durability requests and surface deferred close failures.
 * @param info Mount context.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK Flush(LPCWSTR, PDOKAN_FILE_INFO info) {
    // Volume and directory requests can cover multiple workspaces. File requests cannot.
    const int fd = info->IsDirectory ? -1 : Descriptor(info);
    return Context(info).drive_.Flush(fd) < 0 ? Failure() : STATUS_SUCCESS;
}

/**
 * @brief Fill shared NT directory and file fields from a single revision.
 * @param entry Metadata to expose.
 * @param data Destination file or directory record.
 */
template <class Record>
void Describe(const Version& entry, Record& data) {
    constexpr ULONGLONG epoch = 116444736000000000ULL;
    const ULONGLONG     ticks =
        entry.time_ > 0 ? epoch + static_cast<ULONGLONG>(entry.time_) * 10 : epoch;
    const bool directory  = (entry.mode_ & 0170000) == 0040000;
    data.dwFileAttributes = directory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    data.ftLastWriteTime  = {static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    data.ftCreationTime = data.ftLastAccessTime = data.ftLastWriteTime;
    data.nFileSizeLow                           = static_cast<DWORD>(entry.size_);
    data.nFileSizeHigh                          = static_cast<DWORD>(entry.size_ >> 32);
}

/**
 * @brief Query a retained descriptor or the current path when no open exists.
 * @param name Absolute driver path.
 * @param data Receives Win32 metadata and the stable file identity.
 * @param info Current driver request.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK
Query(LPCWSTR name, LPBY_HANDLE_FILE_INFORMATION data, PDOKAN_FILE_INFO info) {
    auto&       volume = Context(info).drive_.volume_;
    std::string path;
    Version     entry;
    if (!info->Context && !Path(name, path)) {
        return STATUS_OBJECT_NAME_INVALID;
    }
    if ((info->Context ? volume.Fstat(Descriptor(info), entry) : volume.Stat(path, entry)) < 0) {
        return Failure();
    }
    *data = {};
    Describe(entry, *data);
    const auto identity        = entry.identity_ ? entry.identity_ : entry.version_;
    data->nFileIndexLow        = static_cast<DWORD>(identity);
    data->nFileIndexHigh       = static_cast<DWORD>(identity >> 32);
    data->nNumberOfLinks       = 1;
    data->dwVolumeSerialNumber = 0x53545241;
    return STATUS_SUCCESS;
}

/**
 * @brief Enumerate immediate children using Dokany's kernel pattern matching.
 * @param name Directory name for requests without a descriptor.
 * @param fill Driver-supplied entry collector.
 * @param info Current directory handle.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK List(LPCWSTR name, PFillFindData fill, PDOKAN_FILE_INFO info) {
    auto&       volume = Context(info).drive_.volume_;
    std::string path;
    if (info->Context) {
        if (volume.Path(Descriptor(info), path) < 0) {
            return Failure();
        }
    } else if (!Path(name, path)) {
        return STATUS_OBJECT_NAME_INVALID;
    }

    std::vector<std::string> names;
    if (volume.Readdir(path, names) < 0) {
        return Failure();
    }
    if (path != "/") {
        path += '/';
    }
    const auto prefix = path.size();
    for (const auto& child : names) {
        WIN32_FIND_DATAW record{};
        if (child.find_first_of("\\:") != child.npos ||
            !MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, child.c_str(), -1, record.cFileName, MAX_PATH)) {
            return STATUS_OBJECT_NAME_INVALID;
        }

        Version entry;
        path.resize(prefix);
        path.append(child);
        if (volume.Stat(path, entry) < 0) {
            if (errno == ENOENT) {
                continue;
            }
            return Failure();
        }
        Describe(entry, record);
        if (fill(&record, info)) {
            break;
        }
    }
    return STATUS_SUCCESS;
}

/**
 * @brief Check delete disposition without removing a name until cleanup.
 * @param info File handle and the requested disposition.
 * @return NT status, including success for cancellation.
 */
NTSTATUS DOKAN_CALLBACK DeleteRegular(LPCWSTR, PDOKAN_FILE_INFO info) {
    if (info->DeletePending && Context(info).drive_.Remove(Descriptor(info), false, false) < 0) {
        return Failure();
    }
    return STATUS_SUCCESS;
}

/**
 * @brief Prevent deleting a nonempty directory or the volume root.
 * @param info Directory handle and the requested disposition.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK DeleteFolder(LPCWSTR, PDOKAN_FILE_INFO info) {
    if (info->DeletePending && Context(info).drive_.Remove(Descriptor(info), true, false) < 0) {
        return Failure();
    }
    return STATUS_SUCCESS;
}

/**
 * @brief Perform same-volume rename and editor replace-on-save.
 * @param target New absolute name.
 * @param replace Allow replacement of an existing file.
 * @param info Source handle.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK Move(LPCWSTR, LPCWSTR target, BOOL replace, PDOKAN_FILE_INFO info) {
    std::string path;
    if (!Path(target, path)) {
        return STATUS_OBJECT_NAME_INVALID;
    }
    return Context(info).drive_.Move(Descriptor(info), path, replace) < 0 ? Failure()
                                                                          : STATUS_SUCCESS;
}

/**
 * @brief Change logical EOF.
 * @param bytes New size.
 * @param info File handle.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK Resize(LPCWSTR, LONGLONG bytes, PDOKAN_FILE_INFO info) {
    return Context(info).drive_.Resize(Descriptor(info), bytes, false) < 0 ? Failure()
                                                                           : STATUS_SUCCESS;
}

/**
 * @brief Process allocation changes without exposing unwritten reserved bytes.
 * @param bytes Requested allocation length.
 * @param info File handle.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK Allocate(LPCWSTR, LONGLONG bytes, PDOKAN_FILE_INFO info) {
    return Context(info).drive_.Resize(Descriptor(info), bytes, true) < 0 ? Failure()
                                                                          : STATUS_SUCCESS;
}

/**
 * @brief Bound free space by the volume quota and actual host free bytes.
 * @param available Space available to the caller.
 * @param total Volume quota.
 * @param freeBytes Current remaining space.
 * @param info Mounted workspace.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK
SpaceInfo(PULONGLONG available, PULONGLONG total, PULONGLONG freeBytes, PDOKAN_FILE_INFO info) {
    auto&        volume = Context(info).drive_.volume_;
    Options      settings;
    std::int64_t bytes = 0, files = 0;
    if (volume.Settings(settings) < 0 || volume.Capacity(bytes, files) < 0) {
        return Failure();
    }
    *available = *freeBytes = static_cast<ULONGLONG>(bytes);
    *total                  = static_cast<ULONGLONG>(settings.max_volume_size_);
    return STATUS_SUCCESS;
}

/**
 * @brief Advertise only the filesystem features implemented by this adapter.
 * @param label Receives the volume name.
 * @param labelSize Capacity in wide characters.
 * @param serial Receives the volume serial.
 * @param maximum Receives the maximum component size.
 * @param flags Receives filesystem capabilities.
 * @param type Receives the filesystem name.
 * @param typeSize Capacity in wide characters.
 * @return NT status.
 */
NTSTATUS DOKAN_CALLBACK VolumeInfo(
    LPWSTR  label,
    DWORD   labelSize,
    LPDWORD serial,
    LPDWORD maximum,
    LPDWORD flags,
    LPWSTR  type,
    DWORD   typeSize,
    PDOKAN_FILE_INFO) {
    constexpr wchar_t name[] = L"Strata";
    if (labelSize < std::size(name) || typeSize < std::size(name)) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    std::copy_n(name, std::size(name), label);
    std::copy_n(name, std::size(name), type);
    *serial  = 0x53545241;
    *maximum = 255;
    *flags   = FILE_CASE_SENSITIVE_SEARCH | FILE_CASE_PRESERVED_NAMES | FILE_UNICODE_ON_DISK;
    return STATUS_SUCCESS;
}

}

/**
 * @brief Build the file operation table without a link dependency on dokan2.dll.
 * @return Initialized table with unsupported operations left null.
 */
DOKAN_OPERATIONS DokanOperations() noexcept {
    DOKAN_OPERATIONS operations{};
    operations.ZwCreateFile         = Open;
    operations.Cleanup              = Cleanup;
    operations.CloseFile            = Close;
    operations.ReadFile             = Read;
    operations.WriteFile            = Write;
    operations.FlushFileBuffers     = Flush;
    operations.GetFileInformation   = Query;
    operations.FindFiles            = List;
    operations.DeleteFile           = DeleteRegular;
    operations.DeleteDirectory      = DeleteFolder;
    operations.MoveFile             = Move;
    operations.SetEndOfFile         = Resize;
    operations.SetAllocationSize    = Allocate;
    operations.GetDiskFreeSpace     = SpaceInfo;
    operations.GetVolumeInformation = VolumeInfo;
    return operations;
}

}

#endif
