/**
 * @file realpath.cc
 * @brief Resolves real filesystem paths with explicit missing-component policies.
 */

#include "../files/large-file-offsets.h"
#include "../files/posix-support.h"

#include "path.h"
#include "detail.h"
#include "../functional/scope-exit.h"
#include "../thread/scoped-blocking-call.h"

#include <algorithm>
#include <cerrno>
#include <map>

#ifdef _WIN32
#include <windows.h>
#elif defined(COMMON_HAS_POSIX_FILES)
#include <sys/stat.h>
#endif

namespace XOS::Common::Path {
namespace {

using namespace Detail;
using Resolution = PathResult<std::string>;

/**
 * @brief Cap uncached link expansions for one path lookup.
 */
constexpr std::size_t kMaxLinkExpansions = 256;

/**
 * @brief Determine whether the selected mode suppresses an error.
 * @param mode Requested resolution policy.
 * @param error Error from probing or resolving a component.
 * @return True when resolving may continue.
 */
bool IgnoreError(RealPathMode mode, const std::error_code& error) {
    return mode == RealPathMode::BEST_EFFORT ||
           (mode == RealPathMode::ALLOW_MISSING && error == std::errc::no_such_file_or_directory);
}

#ifdef _WIN32
/**
 * @brief Resolve an existing path through the Windows object manager.
 * @param path Native path to open.
 * @return Final path in long-name syntax or a Win32 error.
 */
Resolution FinalName(const std::filesystem::path& path) {
    const auto handle = CreateFileW(
        path.c_str(),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return Resolution::Failure(WinError(GetLastError()));
    }
    const ScopeExit close([handle]() noexcept { CloseHandle(handle); });
    std::wstring    buffer(260, L'\0');
    for (;;) {
        const auto length = GetFinalPathNameByHandleW(
            handle,
            buffer.data(),
            static_cast<DWORD>(buffer.size()),
            FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (length == 0) {
            return Resolution::Failure(WinError(GetLastError()));
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return Resolution::Success(EncodeNative(std::filesystem::path(std::move(buffer))));
        }
        buffer.resize(length);
    }
}

/**
 * @brief Resolve the highest accessible parent and append unresolved names.
 * @param text Original spelling.
 * @param mode Filesystem error policy.
 * @return Final path or an unhandled error.
 */
Resolution Resolve(std::string_view text, RealPathMode mode) {
    if (NormCase(text) == "nul") {
        return Resolution::Success("\\\\.\\NUL");
    }
    auto absolute = AbsPath(text);
    if (!absolute) {
        return Resolution::Failure(absolute.GetError());
    }
    std::string candidate = std::move(absolute).GetValue();
    if (HasNul(candidate)) {
        return mode == RealPathMode::BEST_EFFORT
                   ? Resolution::Success(std::move(candidate))
                   : Resolution::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::vector<std::string> suffix;
    std::vector<std::string> visitedLinks;
    const bool               hadPrefix = candidate.starts_with("\\\\?\\");
    for (;;) {
        const auto native   = MakeNative(candidate);
        auto       resolved = FinalName(native);
        if (resolved) {
            auto name = std::move(resolved).GetValue();
            if (!hadPrefix && name.starts_with("\\\\?\\")) {
                const auto shortName =
                    name.starts_with("\\\\?\\UNC\\") ? "\\\\" + name.substr(8) : name.substr(4);
                const auto check = FinalName(MakeNative(shortName));
                if (check && check.GetValue() == name) {
                    name = shortName;
                }
            }
            candidate = std::move(name);
            break;
        }
        if (!IgnoreError(mode, resolved.GetError())) {
            return resolved;
        }

        std::error_code error;
        const auto      link = std::filesystem::read_symlink(native, error);
        if (!error) {
            const auto found = std::find(visitedLinks.begin(), visitedLinks.end(), candidate);
            if (found == visitedLinks.end() && visitedLinks.size() < kMaxLinkExpansions) {
                visitedLinks.push_back(candidate);
                candidate = NormPath(Join(DirName(candidate), link));
                continue;
            }
            if (mode != RealPathMode::BEST_EFFORT) {
                return Resolution::Failure(
                    std::make_error_code(std::errc::too_many_symbolic_link_levels));
            }
        }
        auto [parent, name] = Split(candidate);
        if (parent.empty() || name.empty()) {
            break;
        }
        suffix.push_back(std::move(name));
        candidate = std::move(parent);
    }
    for (auto part = suffix.rbegin(); part != suffix.rend(); ++part) {
        if (!candidate.empty() && !IsSeparator(candidate.back())) {
            candidate.push_back(kSeparator);
        }
        candidate.append(*part);
    }
    return Resolution::Success(std::move(candidate));
}
#elif defined(COMMON_HAS_POSIX_FILES)
/**
 * @brief Tracks an unresolved path or link target through nested link expansion.
 */
struct Frame {
    /**
     * @brief Owned symlink target for a nested expansion. The first frame borrows the input.
     */
    std::string target_;

    /**
     * @brief Symlink whose active-expansion marker is removed when this frame completes.
     */
    std::string source_;

    /**
     * @brief Offset of the next component, with npos indicating completion.
     */
    std::size_t offset_ = 0;

    /**
     * @brief Whether the target was resolved without suppressing a filesystem error.
     */
    bool complete_ = true;
};

/**
 * @brief Walk an absolute result while resolving each encountered symlink.
 * @param text Path spelling with syntactic parents still present.
 * @param mode Filesystem error policy.
 * @return Canonical absolute path or an unhandled error.
 */
Resolution Resolve(std::string_view text, RealPathMode mode) {
    auto initial = text.starts_with('/') ? Resolution::Success("/") : AbsPath(".");
    if (!initial) {
        return initial;
    }
    auto                               output = std::move(initial).GetValue();
    std::vector<Frame>                 frames(1);
    std::map<std::string, std::string> resolvedDirectories;
    std::size_t                        expansions      = 0;
    bool                               outputDirectory = true;
    while (!frames.empty()) {
        auto& frame = frames.back();
        if (frame.offset_ == text.npos) {
            const bool complete = frame.complete_;
            // Only directories can be reused as path prefixes without repeating the type check.
            if (complete && outputDirectory && !frame.source_.empty()) {
                resolvedDirectories.try_emplace(std::move(frame.source_), output);
            }
            frames.pop_back();
            if (!complete && !frames.empty()) {
                frames.back().complete_ = false;
            }
            continue;
        }
        const auto input = frames.size() == 1 ? text : std::string_view(frame.target_);
        const auto end   = input.find('/', frame.offset_);
        const auto name =
            input.substr(frame.offset_, end == input.npos ? end : end - frame.offset_);
        frame.offset_ = end == input.npos ? end : end + 1;
        if (name.empty() || name == ".") {
            continue;
        }
        if (name == "..") {
            output.resize(std::max<std::size_t>(1, output.rfind('/')));
            outputDirectory = true;
            continue;
        }
        const auto parentLength = output.size();
        if (output.back() != '/') {
            output.push_back('/');
        }
        output.append(name);
        struct stat info{};
        const bool  terminator = HasNul(output);
        if (terminator || ::lstat(output.c_str(), &info) != 0) {
            const auto error = terminator ? std::make_error_code(std::errc::invalid_argument)
                                          : std::error_code(errno, std::generic_category());
            if (!IgnoreError(mode, error)) {
                return Resolution::Failure(error);
            }
            frame.complete_ = false;
            continue;
        }
        if (!S_ISLNK(info.st_mode)) {
            outputDirectory = S_ISDIR(info.st_mode);
            if (mode != RealPathMode::BEST_EFFORT && !outputDirectory &&
                std::any_of(frames.begin(), frames.end(), [](const Frame& pending) {
                    return pending.offset_ != std::string_view::npos;
                })) {
                return Resolution::Failure(std::make_error_code(std::errc::not_a_directory));
            }
            continue;
        }
        if (const auto resolved = resolvedDirectories.find(output);
            resolved != resolvedDirectories.end()) {
            output          = resolved->second;
            outputDirectory = true;
            continue;
        }
        const auto cycle =
            std::find_if(frames.begin() + 1, frames.end(), [&output](const Frame& pending) {
                return pending.source_ == output;
            });
        if (cycle != frames.end() || expansions == kMaxLinkExpansions) {
            if (mode != RealPathMode::BEST_EFFORT) {
                return Resolution::Failure(
                    std::make_error_code(std::errc::too_many_symbolic_link_levels));
            }
            frame.complete_ = false;
            continue;
        }
        std::error_code error;
        auto            target = std::filesystem::read_symlink(output, error);
        if (error) {
            if (!IgnoreError(mode, error)) {
                return Resolution::Failure(error);
            }
            frame.complete_ = false;
            continue;
        }
        frames.push_back({std::move(target).native(), output});
        ++expansions;
        output.resize(frames.back().target_.starts_with('/') ? 1 : parentLength);
        outputDirectory = true;
    }
    return Resolution::Success(std::move(output));
}
#endif

}  // namespace

/**
 * @brief Resolve paths with native link and absolute-path handling.
 * @param path Borrowed path.
 * @param mode Filesystem error policy.
 * @return Absolute spelling or a filesystem error.
 */
PathResult<std::string> RealPath(PathView path, RealPathMode mode) {
#ifdef __wasi__
    static_cast<void>(path);
    static_cast<void>(mode);
    return Resolution::Failure(std::make_error_code(std::errc::operation_not_supported));
#else
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        const Text text(path);
#if defined(_WIN32) || defined(COMMON_HAS_POSIX_FILES)
        return Resolve(text.Get(), mode);
#else
        static_cast<void>(mode);
        return Resolution::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
    } catch (const std::filesystem::filesystem_error& error) {
        return Resolution::Failure(error.code());
    }
#endif
}

}  // namespace XOS::Common::Path
