/**
 * @file system.cc
 * @brief Provides filesystem space, account and terminal queries.
 */

#include "shutil.h"
#include "../posix-support.h"
#include "detail.h"
#include "../util.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <array>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <span>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(COMMON_HAS_POSIX_FILES)
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace XOS::Common::Shutil {
namespace {

using namespace Detail;

/**
 * @brief Parse a positive terminal dimension from the process environment.
 * @param name Fixed environment variable name.
 * @return Dimension, or zero if unavailable.
 */
unsigned Dimension(const char* name) {
    const auto* entry = std::getenv(name);
    if (!entry) {
        return 0;
    }
    const std::string_view text(entry);
    unsigned               value  = 0;
    const auto             result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() ? value : 0;
}

#if defined(COMMON_HAS_POSIX_FILES) && defined(AT_FDCWD) && defined(AT_SYMLINK_NOFOLLOW)
#if defined(__ANDROID__) && __ANDROID_API__ < 24
/**
 * @brief Adapt Bionic's thread-local group lookup for API 21–23 build targets.
 * @param name Null-terminated group name.
 * @param entry Receives the numeric group ID on success.
 * @param buffer Unused caller-owned storage.
 * @param capacity Unused caller-owned storage size.
 * @param result Receives the entry pointer, or null if no group was found.
 * @return Zero on success or lookup miss without a native error, otherwise a POSIX error number.
 */
int LookupAndroidGroup(
    const char*                  name,
    struct group*                entry,
    [[maybe_unused]] char*       buffer,
    [[maybe_unused]] std::size_t capacity,
    struct group**               result) {
    // Copy the ID before another lookup on this thread can reuse Bionic's group record.
    const int savedError = errno;
    errno                = 0;
    const auto* found    = ::getgrnam(name);
    const int   error    = errno;
    errno                = savedError;
    *result              = nullptr;
    if (!found) {
        return error;
    }
    entry->gr_gid = found->gr_gid;
    *result       = entry;
    return 0;
}
#endif

/**
 * @brief Convert a supplied POSIX account name or numeric ID to its kernel representation.
 * @tparam Id Native user or group ID type.
 * @tparam Entry Account database record type.
 * @param account Borrowed caller argument.
 * @param lookup Reentrant database lookup function.
 * @param field Numeric identifier in the database record.
 * @return Numeric ID, the native unchanged value, or an error.
 */
template <class Id, class Entry>
Path::PathResult<Id> LookupAccount(
    const Account& account,
    int (*lookup)(const char*, Entry*, char*, std::size_t, Entry**),
    Id Entry::* field) {
    using Return = Path::PathResult<Id>;
    if (std::holds_alternative<std::monostate>(account)) {
        return Return::Success(static_cast<Id>(-1));
    }
    if (const auto* number = std::get_if<std::uint64_t>(&account)) {
        if (*number >= std::numeric_limits<Id>::max()) {
            return Return::Failure(Error(std::errc::invalid_argument));
        }
        return Return::Success(static_cast<Id>(*number));
    }
    const auto spelling = std::get<std::string_view>(account);
    if (spelling.empty() || Path::Detail::HasNul(spelling)) {
        return Return::Failure(Error(std::errc::invalid_argument));
    }
    // Use stack storage for typical account entries and allocate only when the database needs more.
    constexpr std::size_t  kMaxLookupBytes = 1024 * 1024;
    const std::string      name(spelling);
    std::array<char, 1024> scratch;
    std::vector<char>      expanded;
    std::span<char>        buffer(scratch);
    Entry                  entry{};
    Entry*                 found = nullptr;
    for (;;) {
        const auto status = lookup(name.c_str(), &entry, buffer.data(), buffer.size(), &found);
        if (status == 0) {
            return found ? Return::Success(found->*field)
                         : Return::Failure(Error(std::errc::no_such_file_or_directory));
        }
        if (status != ERANGE || buffer.size() >= kMaxLookupBytes) {
            return Return::Failure(std::error_code(status, std::generic_category()));
        }
        expanded.resize(buffer.size() * 2);
        buffer = expanded;
    }
}
#endif

}  // namespace

/**
 * @brief Report filesystem capacity and free space from one native query.
 * @param path Path on the requested filesystem.
 * @return Disk usage counters or an error.
 */
Path::PathResult<DiskUsageInfo> DiskUsage(Path::PathView path) {
    using Return = Path::PathResult<DiskUsageInfo>;
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  storage;
        const auto& native = Path::Detail::BorrowNative(path, storage);
        if (!IsValidFilePath(native)) {
            return Return::Failure(Error(std::errc::invalid_argument));
        }
        std::error_code error;
        const auto      info = std::filesystem::space(native, error);
        if (error) {
            return Return::Failure(error);
        }
        if (info.capacity == std::numeric_limits<std::uintmax_t>::max() ||
            info.free > info.capacity || info.available > info.free) {
            return Return::Failure(Error(std::errc::value_too_large));
        }
        return Return::Success(
            DiskUsageInfo{info.capacity, info.capacity - info.free, info.available});
    } catch (const std::filesystem::filesystem_error& error) {
        return Return::Failure(error.code());
    }
}

/**
 * @brief Change POSIX ownership with optional final-link control.
 * @param path Path to update.
 * @param user Borrowed user selector.
 * @param group Borrowed group selector.
 * @param followSymlinks Whether to dereference the final link.
 * @return Empty code on success or a native error.
 */
std::error_code
Chown(Path::PathView path, const Account& user, const Account& group, bool followSymlinks) {
#if defined(COMMON_HAS_POSIX_FILES) && defined(AT_FDCWD) && defined(AT_SYMLINK_NOFOLLOW)
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    if (std::holds_alternative<std::monostate>(user) &&
        std::holds_alternative<std::monostate>(group)) {
        return Error(std::errc::invalid_argument);
    }
    try {
        NativePath  scratch;
        const auto& native = Path::Detail::BorrowNative(path, scratch);
        if (!IsValidFilePath(native)) {
            return Error(std::errc::invalid_argument);
        }
        const auto owner = LookupAccount(user, getpwnam_r, &passwd::pw_uid);
        if (!owner) {
            return owner.GetError();
        }
#if defined(__ANDROID__) && __ANDROID_API__ < 24
        const auto groupId = LookupAccount(group, LookupAndroidGroup, &::group::gr_gid);
#else
        const auto groupId = LookupAccount(group, getgrnam_r, &::group::gr_gid);
#endif
        if (!groupId) {
            return groupId.GetError();
        }
        if (::fchownat(
                AT_FDCWD,
                native.c_str(),
                owner.GetValue(),
                groupId.GetValue(),
                followSymlinks ? 0 : AT_SYMLINK_NOFOLLOW) != 0) {
            return {errno, std::generic_category()};
        }
        return {};
    } catch (const std::filesystem::filesystem_error& error) {
        return error.code();
    }
#else
    static_cast<void>(path);
    static_cast<void>(user);
    static_cast<void>(group);
    static_cast<void>(followSymlinks);
    return Error(std::errc::operation_not_supported);
#endif
}

/**
 * @brief Prefer explicit dimensions and query stdout for any missing values.
 * @param fallback Column and line defaults.
 * @return Current terminal size or positive defaults supplied by the caller.
 */
std::pair<unsigned, unsigned> GetTerminalSize(std::pair<unsigned, unsigned> fallback) {
    const auto columns = Dimension("COLUMNS");
    const auto lines   = Dimension("LINES");
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if ((!columns || !lines) &&
        GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        fallback.first  = static_cast<unsigned>(info.srWindow.Right - info.srWindow.Left + 1);
        fallback.second = static_cast<unsigned>(info.srWindow.Bottom - info.srWindow.Top + 1);
    }
#elif defined(COMMON_HAS_POSIX_FILES)
    struct winsize size{};
    if ((!columns || !lines) && ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0) {
        fallback.first  = size.ws_col ? size.ws_col : fallback.first;
        fallback.second = size.ws_row ? size.ws_row : fallback.second;
    }
#endif
    return {columns ? columns : fallback.first, lines ? lines : fallback.second};
}

}  // namespace XOS::Common::Shutil
