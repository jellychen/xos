/**
 * @file identity.cc
 * @brief Queries Windows process identity and converts owned paths and arguments to UTF-8.
 */

#include "../../native.h"

#include <climits>
#include <memory>

#include <windows.h>
#include <sddl.h>
#include <shellapi.h>
#include <tlhelp32.h>

namespace XOS::Me {

namespace {

/**
 * @brief Converts borrowed UTF-16 without keeping a pointer to the source.
 * @param text Native text valid for this call.
 * @return Owned UTF-8 bytes, or nullopt for an invalid sequence.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> ToUtf8(std::wstring_view text) {
    /*
     * Empty arguments are legal and need no Win32 conversion.
     */
    if (text.empty()) {
        return std::string{};
    }

    /*
     * Both conversion passes use the same bounded input.
     */
    const auto length = static_cast<int>(text.size());
    const int  size   = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return std::nullopt;
    }
    std::string result(size, '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            text.data(),
            length,
            result.data(),
            size,
            nullptr,
            nullptr) != size) {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief Looks up the process entry without retaining the snapshot handle.
 * @return Current entry or nullopt when enumeration fails.
 */
[[nodiscard]] std::optional<PROCESSENTRY32W> FindProcess() noexcept {
    /*
     * Toolhelp signals failure with INVALID_HANDLE_VALUE rather than null.
     */
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }
    std::unique_ptr<void, decltype(&CloseHandle)> owner(snapshot, CloseHandle);

    /*
     * Stop at our PID. Other entries may disappear during the scan.
     */
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL found = Process32FirstW(snapshot, &entry); found;
         found      = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == GetCurrentProcessId()) {
            return entry;
        }
    }
    return std::nullopt;
}

/**
 * @brief Formats one process token SID in canonical ASCII form.
 * @param kind TokenUser or TokenPrimaryGroup.
 * @return Owned SID or nullopt on access or conversion failure.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> ReadIdentity(TOKEN_INFORMATION_CLASS kind) {
    /*
     * Keep the token open through both size and data queries.
     */
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return std::nullopt;
    }
    std::unique_ptr<void, decltype(&CloseHandle)> owner(token, CloseHandle);
    DWORD                                         size = 0;
    GetTokenInformation(token, kind, nullptr, 0, &size);
    if (!size) {
        return std::nullopt;
    }

    /*
     * The SID is borrowed from this buffer until the conversion completes.
     */
    auto buffer = std::make_unique<unsigned char[]>(size);
    if (!GetTokenInformation(token, kind, buffer.get(), size, &size)) {
        return std::nullopt;
    }
    PSID  sid  = kind == TokenUser
                     ? reinterpret_cast<TOKEN_USER*>(buffer.get())->User.Sid
                     : reinterpret_cast<TOKEN_PRIMARY_GROUP*>(buffer.get())->PrimaryGroup;
    char* text = nullptr;
    if (!ConvertSidToStringSidA(sid, &text)) {
        return std::nullopt;
    }
    std::unique_ptr<void, decltype(&LocalFree)> copy(text, LocalFree);
    return std::string(text);
}

}  // namespace

/**
 * @brief Reads the current process ID.
 * @return Native process ID, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> GetProcessId() noexcept {
    return GetCurrentProcessId();
}

/**
 * @brief Reads the parent ID reported by the host.
 * @return Parent ID, possibly zero, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> GetParentProcessId() noexcept {
    if (const auto entry = FindProcess()) {
        return entry->th32ParentProcessID;
    }
    return std::nullopt;
}

/**
 * @brief Identifies the effective user or Windows token user.
 * @return Owned decimal UID or SID, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetUserId() {
    return ReadIdentity(TokenUser);
}

/**
 * @brief Identifies the effective group or Windows token primary group.
 * @return Owned decimal GID or SID, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetGroupId() {
    return ReadIdentity(TokenPrimaryGroup);
}

/**
 * @brief Reads the live working directory. Coordinate concurrent changes externally.
 * @return Owned directory path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetWorkingDirectory() {
    /*
     * A concurrent change can invalidate an earlier buffer size. The larger
     * return value includes the terminator only when the buffer was too small.
     */
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD size = GetCurrentDirectoryW(static_cast<DWORD>(path.size()), path.data());
        if (!size) {
            return std::nullopt;
        }
        if (size < path.size()) {
            return ToUtf8(std::wstring_view(path.data(), size));
        }
        path.resize(size);
    }
}

/**
 * @brief Changes the working directory shared by all threads.
 * @param path Borrowed nonempty directory path without embedded NUL.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetWorkingDirectory(std::string_view path) {
    /*
     * Reject embedded terminators and lengths that Win32 cannot represent.
     */
    if (path.empty() || path.find('\0') != path.npos || path.size() > INT_MAX) {
        return false;
    }

    /*
     * UTF-8 requires at most one UTF-16 unit per input byte.
     */
    const int    length = static_cast<int>(path.size());
    std::wstring wide(path.size(), L'\0');
    return MultiByteToWideChar(
               CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), length, wide.data(), length) > 0 &&
           SetCurrentDirectoryW(wide.c_str());
}

/**
 * @brief Queries the program image independently of its mutable name.
 * @return Owned native image path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetExecutablePath() {
    /*
     * Retry a truncated module path up to the native extended path limit.
     */
    for (DWORD capacity = 512; capacity <= 32768; capacity *= 2) {
        std::wstring path(capacity, L'\0');
        const DWORD  size = GetModuleFileNameW(nullptr, path.data(), capacity);
        if (!size) {
            return std::nullopt;
        }
        if (size < capacity) {
            return ToUtf8(std::wstring_view(path.data(), size));
        }
    }
    return std::nullopt;
}

/**
 * @brief Reads the runtime process name or executable basename.
 * @return Owned name, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetProcessName() {
    /*
     * Keep the file extension in the native image name.
     */
    if (const auto path = GetExecutablePath()) {
        return path->substr(path->find_last_of("/\\") + 1);
    }
    return std::nullopt;
}

/**
 * @brief Changes the process label where supported, leaving the image path intact.
 * @param name Borrowed nonempty name without NUL, at most 15 bytes on Linux.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetProcessName(std::string_view name) {
    /*
     * A console title or thread label does not rename the process image.
     */
    (void)name;
    return false;
}

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * Keep the shell allocation alive until all UTF-16 arguments are copied.
     */
    int  count     = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) {
        return std::nullopt;
    }
    std::unique_ptr<void, decltype(&LocalFree)> owner(arguments, LocalFree);
    Arguments                                   result;
    result.reserve(count);
    for (int index = 0; index < count; ++index) {
        /*
         * An unrepresentable argument would shift the remaining indices.
         */
        auto value = ToUtf8(arguments[index]);
        if (!value) {
            return std::nullopt;
        }
        result.push_back(std::move(*value));
    }
    return result;
}

namespace Detail {

/**
 * @brief Adds platform thread, handle and storage counters.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadCounters(ResourceUsage& usage) {
    /*
     * Release the enumeration snapshot before measuring the process handle count.
     */
    if (const auto entry = FindProcess()) {
        usage.thread_count_ = entry->cntThreads;
    }
    DWORD count = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &count)) {
        usage.descriptor_count_ = count;
    }

    /*
     * Windows includes non-file transfers in these process counters.
     */
    IO_COUNTERS io{};
    if (GetProcessIoCounters(GetCurrentProcess(), &io)) {
        usage.read_bytes_    = io.ReadTransferCount;
        usage.written_bytes_ = io.WriteTransferCount;
    }
}

}  // namespace Detail

}  // namespace XOS::Me
