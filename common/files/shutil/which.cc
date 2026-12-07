/**
 * @file which.cc
 * @brief Searches native executable paths without a shell.
 */

#include "shutil.h"
#include "detail.h"
#include "../util.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <algorithm>
#include <cstdlib>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace XOS::Common::Shutil {
namespace {

using namespace Detail;

/**
 * @brief Read a path list from the native process environment.
 * @param name Environment variable name.
 * @return Owned value when the variable is set.
 */
std::optional<std::string> Variable(const char* name) {
    const std::string expression = "${" + std::string(name) + "}";
    auto              text       = Path::ExpandVars(expression);
    if (text != expression) {
        return text;
    }
    return std::nullopt;
}

/**
 * @brief Split a path or suffix list while keeping empty entries.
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

/**
 * @brief Check access and reject directories.
 * @param path Candidate path.
 * @param mode Access bitmask.
 * @return True when a candidate qualifies.
 */
bool Accessible(const NativePath& path, int mode) {
#ifdef _WIN32
    return _waccess(path.c_str(), mode & ~1) == 0 && !Path::IsDir(path);
#elif defined(__unix__) || defined(__APPLE__)
    return ::access(path.c_str(), mode) == 0 && !Path::IsDir(path);
#else
    return mode == 0 && Path::Exists(path) && !Path::IsDir(path);
#endif
}

}  // namespace

/**
 * @brief Select the first qualifying executable in an explicit or environment search path.
 * @param command Name or qualified path.
 * @param mode Read, write and execute access mask.
 * @param searchPath Borrowed custom path list when present.
 * @return Native path preserving the selected candidate's relative or absolute form.
 */
std::optional<std::filesystem::path>
Which(Path::PathView command, int mode, std::optional<std::string_view> searchPath) {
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
        const auto  spelling  = Path::Detail::EncodeNative(cmd);
        const bool  qualified = !Path::DirName(spelling).empty();
        std::string ownedPath;
        if (!searchPath && !qualified) {
#ifdef _WIN32
            ownedPath = Variable("PATH").value_or(".;C:\\bin");
#else
            ownedPath = Variable("PATH").value_or("/bin:/usr/bin");
#endif
            searchPath = ownedPath;
        }
        if (!qualified && searchPath->empty()) {
            return std::nullopt;
        }
#ifdef _WIN32
        constexpr char kListSeparator = ';';
        const auto     suffixList =
            Variable("PATHEXT").value_or(".COM;.EXE;.BAT;.CMD;.VBS;.JS;.WS;.MSC");
        const auto suffixes    = Parts(suffixList, ';');
        const auto commandName = Path::NormCase(spelling);
        const bool recognized =
            std::any_of(suffixes.begin(), suffixes.end(), [&commandName](std::string_view suffix) {
                return !suffix.empty() && commandName.ends_with(Path::NormCase(suffix));
            });
#else
        constexpr char kListSeparator = ':';
#endif
        auto check = [&](const NativePath& candidate) -> std::optional<NativePath> {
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
        for (const auto part : Parts(*searchPath, kListSeparator)) {
            if (!Path::Detail::HasNul(part)) {
                if (auto result = check(Path::Detail::MakeNative(part) / cmd)) {
                    return result;
                }
            }
        }
    } catch (const std::filesystem::filesystem_error&) {
        return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace XOS::Common::Shutil
