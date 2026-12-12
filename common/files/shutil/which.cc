/**
 * @file which.cc
 * @brief Searches native executable paths without a shell.
 */

#include "shutil.h"
#include "../posix-support.h"
#include "detail.h"
#include "../util.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <algorithm>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#elif defined(COMMON_HAS_POSIX_FILES)
#include <unistd.h>
#endif

namespace XOS::Common::Shutil {
namespace {

using namespace Detail;

#ifdef _WIN32
/**
 * @brief Split a suffix list while keeping empty entries.
 * @param list Borrowed list storage.
 * @param separator Delimiter for the host.
 * @return Views valid for as long as the list remains alive.
 */
std::vector<std::string_view> Parts(std::string_view list, char separator) {
    std::vector<std::string_view> result;
    for (;;) {
        const auto end = list.find(separator);
        result.push_back(list.substr(0, end));
        if (end == list.npos) {
            return result;
        }
        list.remove_prefix(end + 1);
    }
}
#endif

/**
 * @brief Check access and reject directories.
 * @param path Candidate path.
 * @param mode Access bitmask.
 * @return True when a candidate qualifies.
 */
bool Accessible(const NativePath& path, int mode) {
#ifdef _WIN32
    return _waccess(path.c_str(), mode & ~1) == 0 && !Path::IsDir(path);
#elif defined(COMMON_HAS_POSIX_FILES)
    return ::access(path.c_str(), mode) == 0 && !Path::IsDir(path);
#else
    return mode == 0 && Path::Exists(path) && !Path::IsDir(path);
#endif
}

}  // namespace

/**
 * @brief Select the first qualifying executable, resolving relative entries individually.
 * @param command Name or qualified path.
 * @param mode Read, write and execute access mask.
 * @param searchPath Borrowed custom path list when present.
 * @param directory Borrowed base for relative candidates, or null to keep them relative.
 * @return Native path to the first qualifying candidate, or no value.
 */
std::optional<NativePath> Detail::WhichAt(
    Path::PathView                  command,
    int                             mode,
    std::optional<std::string_view> searchPath,
    const NativePath*               directory) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    if (mode < 0 || (mode & ~7) != 0) {
        return std::nullopt;
    }
    try {
        NativePath  scratch;
        const auto& cmd = Path::Detail::BorrowNative(command, scratch);
        if (!IsValidFilePath(cmd)) {
            return std::nullopt;
        }
#ifdef _WIN32
        const auto spelling  = Path::Detail::EncodeNative(cmd);
        const bool qualified = !Path::DirName(spelling).empty();
#else
        const bool qualified = cmd.has_parent_path();
#endif
        std::string ownedPath;
        if (!searchPath && !qualified) {
#ifdef _WIN32
            ownedPath = Path::Detail::ReadEnvironment("PATH").value_or(".;C:\\bin");
#else
            ownedPath = Path::Detail::ReadEnvironment("PATH").value_or("/bin:/usr/bin");
#endif
            searchPath = ownedPath;
        }
        if (!qualified && searchPath->empty()) {
            return std::nullopt;
        }
#ifdef _WIN32
        constexpr char kListSeparator = ';';
        const auto     suffixList     = Path::Detail::ReadEnvironment("PATHEXT").value_or(
            ".COM;.EXE;.BAT;.CMD;.VBS;.JS;.WS;.MSC");
        const auto suffixes    = Parts(suffixList, ';');
        const auto commandName = Path::NormCase(spelling);
        const bool recognized =
            std::any_of(suffixes.begin(), suffixes.end(), [&commandName](std::string_view suffix) {
                return !suffix.empty() && commandName.ends_with(Path::NormCase(suffix));
            });
#else
        constexpr char kListSeparator = ':';
#endif
        const auto check = [&](const NativePath& path) -> std::optional<NativePath> {
            // A separator in the base directory is ordinary path data, not part of PATH.
            NativePath  resolved;
            const auto& candidate =
                directory && !path.is_absolute() ? (resolved = *directory / path) : path;
#ifdef _WIN32
            if ((recognized || (mode & 1) == 0) && Accessible(candidate, mode)) {
                return candidate;
            }
            for (const auto suffix : suffixes) {
                if (!suffix.empty()) {
                    auto withSuffix = candidate;
                    withSuffix += Path::Detail::MakeNative(suffix);
                    if (Accessible(withSuffix, mode)) {
                        return withSuffix;
                    }
                }
            }
#else
            if (Accessible(candidate, mode)) {
                return candidate;
            }
#endif
            return std::nullopt;
        };
        if (qualified) {
            return check(cmd);
        }
#ifdef _WIN32
        if ((mode & 1) == 0 || NeedCurrentDirectoryForExePathW(cmd.c_str())) {
            if (auto result = check(NativePath(L".") / cmd)) {
                return result;
            }
        }
#endif
        // Scan lazily so a match near the front need not allocate or split the tail.
        auto remaining = *searchPath;
        for (;;) {
            const auto end  = remaining.find(kListSeparator);
            const auto part = remaining.substr(0, end);
            if (!Path::Detail::HasNul(part)) {
                if (auto result = check(Path::Detail::MakeNative(part) / cmd)) {
                    return result;
                }
            }
            if (end == remaining.npos) {
                break;
            }
            remaining.remove_prefix(end + 1);
        }
    } catch (const std::filesystem::filesystem_error&) {
        return std::nullopt;
    }
    return std::nullopt;
}

/**
 * @brief Select the first qualifying executable in an explicit or environment search path.
 * @param command Name or qualified path.
 * @param mode Read, write and execute access mask.
 * @param searchPath Borrowed custom path list when present.
 * @return Native path preserving the selected candidate's relative or absolute form.
 */
std::optional<std::filesystem::path>
Which(Path::PathView command, int mode, std::optional<std::string_view> searchPath) {
    return Detail::WhichAt(command, mode, searchPath, nullptr);
}

}  // namespace XOS::Common::Shutil
