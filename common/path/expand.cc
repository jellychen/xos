/**
 * @file expand.cc
 * @brief Expands explicit environment and home-directory references.
 */

#include "path.h"
#include "../files/posix-support.h"
#include "detail.h"
#include "../thread/scoped-blocking-call.h"

#include <cerrno>
#include <cstdlib>
#include <optional>

#ifdef _WIN32
#include <windows.h>
#elif defined(COMMON_HAS_POSIX_FILES)
#include <pwd.h>
#include <unistd.h>
#endif

namespace XOS::Common::Path::Detail {

/**
 * @brief Read a process environment entry in the platform's own encoding.
 * @param name Non-terminated variable name.
 * @return Owned value, including an empty value, or no value if unavailable.
 */
std::optional<std::string> ReadEnvironment(std::string_view name) {
    if (name.empty() || HasNul(name)) {
        return std::nullopt;
    }
#ifdef _WIN32
    try {
        const auto   key = MakeNative(name);
        std::wstring value(128, L'\0');
        for (;;) {
            SetLastError(ERROR_SUCCESS);
            const auto length = GetEnvironmentVariableW(
                key.c_str(), value.data(), static_cast<DWORD>(value.size()));
            if (!length) {
                return GetLastError() == ERROR_SUCCESS ? std::optional<std::string>("")
                                                       : std::nullopt;
            }
            if (length < value.size()) {
                value.resize(length);
                return EncodeNative(std::filesystem::path(std::move(value)));
            }
            value.resize(length);
        }
    } catch (const std::filesystem::filesystem_error&) {
        return std::nullopt;
    }
#else
    if (const auto* value = std::getenv(std::string(name).c_str())) {
        return std::string(value);
    }
    return std::nullopt;
#endif
}

}  // namespace XOS::Common::Path::Detail

namespace XOS::Common::Path {
namespace {

using namespace Detail;

/**
 * @brief Resolve the home directory for the active or named user.
 * @param name Account name, empty for the active user.
 * @return Home directory or no value if it cannot be found.
 */
std::optional<std::string> Home(std::string_view name) {
#ifdef _WIN32
    auto home = ReadEnvironment("USERPROFILE");
    if (!home) {
        const auto path = ReadEnvironment("HOMEPATH");
        if (!path) {
            return std::nullopt;
        }
        home = Join(ReadEnvironment("HOMEDRIVE").value_or(""), *path);
    }
    if (!name.empty()) {
        const auto user = ReadEnvironment("USERNAME");
        if (!user || *user != name) {
            if (!user || *user != BaseName(*home)) {
                return std::nullopt;
            }
            home = Join(DirName(*home), name);
        }
    }
    return home;
#else
    if (name.empty()) {
        if (auto value = ReadEnvironment("HOME")) {
            return value;
        }
    } else if (HasNul(name)) {
        return std::nullopt;
    }
#if defined(COMMON_HAS_POSIX_FILES)
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    const std::string        account(name);
    std::vector<char>        storage(1024);
    struct passwd            record{};
    struct passwd*           entry = nullptr;
    for (;;) {
        const auto status =
            name.empty()
                ? getpwuid_r(getuid(), &record, storage.data(), storage.size(), &entry)
                : getpwnam_r(account.c_str(), &record, storage.data(), storage.size(), &entry);
        if (status == 0) {
            return entry && entry->pw_dir ? std::optional<std::string>(entry->pw_dir)
                                          : std::nullopt;
        }
        // NSS can need more temporary storage than the initial small buffer.
        if (status != ERANGE || storage.size() >= 1024 * 1024) {
            return std::nullopt;
        }
        storage.resize(storage.size() * 2);
    }
#else
    return std::nullopt;
#endif
#endif
}

/**
 * @brief Check the characters accepted in an unbraced variable name.
 * @param unit Path byte.
 * @return True when it may belong to the name.
 */
bool NameCharacter(char unit) noexcept {
#ifdef _WIN32
    if (unit == '-') {
        return true;
    }
#endif
    return (unit >= 'a' && unit <= 'z') || (unit >= 'A' && unit <= 'Z') ||
           (unit >= '0' && unit <= '9') || unit == '_';
}

}  // namespace

/**
 * @brief Expand a leading home reference, preserving the spelling of the remaining components.
 * @param path Borrowed input.
 * @return Expanded string or the original input.
 */
std::string ExpandUser(PathView path) {
    const Text text(path);
    const auto spelling = text.Get();
    if (!spelling.starts_with('~')) {
        return std::string(spelling);
    }
    const auto separator = spelling.find_first_of(kSeparators, 1);
    const auto split     = separator == spelling.npos ? spelling.size() : separator;
    auto       home      = Home(spelling.substr(1, split - 1));
    if (!home) {
        return std::string(spelling);
    }
#ifndef _WIN32
    home->resize(home->find_last_not_of('/') + 1);
#endif
    home->append(spelling.substr(split));
#ifndef _WIN32
    if (home->empty()) {
        return "/";
    }
#endif
    return std::move(*home);
}

/**
 * @brief Expand recognized references without parsing or re-expanding their values.
 * @param path Borrowed input.
 * @return Expanded text.
 */
std::string ExpandVars(PathView path) {
    const Text  text(path);
    auto        remaining = text.Get();
    std::string result;
    result.reserve(remaining.size());
    while (!remaining.empty()) {
        const auto start = remaining.front();
#ifdef _WIN32
        if (start == '\'') {
            const auto end   = remaining.find('\'', 1);
            const auto count = end == remaining.npos ? remaining.size() : end + 1;
            result.append(remaining.substr(0, count));
            remaining.remove_prefix(count);
            continue;
        }
        if ((start == '%' || start == '$') && remaining.size() > 1 && remaining[1] == start) {
            result.push_back(start);
            remaining.remove_prefix(2);
            continue;
        }
        if (start == '%' || start == '$') {
#else
        if (start == '$') {
#endif
            auto        nameStart = std::size_t{1};
            std::size_t nameEnd;
            std::size_t count;
            if (start == '%' || remaining.starts_with("${")) {
                const char close = start == '%' ? '%' : '}';
                nameStart += start == '$' ? 1 : 0;
                nameEnd = remaining.find(close, nameStart);
                if (nameEnd == remaining.npos) {
                    result.append(remaining);
                    break;
                }
                count = nameEnd + 1;
            } else {
                nameEnd = nameStart;
                while (nameEnd < remaining.size() && NameCharacter(remaining[nameEnd])) {
                    ++nameEnd;
                }
                count = nameEnd;
            }
            const auto value = ReadEnvironment(remaining.substr(nameStart, nameEnd - nameStart));
            if (value) {
                result.append(*value);
            } else {
                result.append(remaining.substr(0, count));
            }
            remaining.remove_prefix(count);
            continue;
        }
        result.push_back(start);
        remaining.remove_prefix(1);
    }
    return result;
}

}  // namespace XOS::Common::Path
