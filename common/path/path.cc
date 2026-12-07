/**
 * @file path.cc
 * @brief Implements lexical os.path operations using host separator and drive rules.
 */

#include "path.h"
#include "detail.h"
#include "../strings/ascii.h"
#include "../strings/utf8.h"
#include "../thread/scoped-blocking-call.h"

#include <algorithm>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#endif

namespace XOS::Common::Path::Detail {

/**
 * @brief Borrow the original spelling where possible.
 * @param path Argument kept alive by the caller.
 */
Text::Text(PathView path) : view_(path.GetText()) {
    if (const auto* native = path.GetNativePath()) {
#ifdef _WIN32
        encoded_ = EncodeNative(*native);
#else
        view_ = native->native();
#endif
    }
}

/**
 * @brief Read the borrowed or converted spelling.
 * @return View valid for the lifetime of the spelling.
 */
std::string_view Text::Get() const noexcept {
#ifdef _WIN32
    if (!encoded_.empty()) {
        return encoded_;
    }
#endif
    return view_;
}

/**
 * @brief Preserve the original separator spelling while identifying root boundaries.
 * @param path Original path.
 * @return Views of drive, root and tail.
 */
Root ParseRoot(std::string_view path) noexcept {
#ifdef _WIN32
    if (!path.empty() && IsSeparator(path[0])) {
        if (path.size() > 1 && IsSeparator(path[1])) {
            // The extended UNC spelling includes another prefix before the server and share.
            const bool extendedUnc = path.size() >= 8 && path[2] == '?' && IsSeparator(path[3]) &&
                                     (path[4] == 'U' || path[4] == 'u') &&
                                     (path[5] == 'N' || path[5] == 'n') &&
                                     (path[6] == 'C' || path[6] == 'c') && IsSeparator(path[7]);
            const auto serverEnd = path.find_first_of(kSeparators, extendedUnc ? 8 : 2);
            const auto shareEnd =
                serverEnd == path.npos ? path.npos : path.find_first_of(kSeparators, serverEnd + 1);
            if (shareEnd == path.npos) {
                return {path, {}, {}};
            }
            return {path.substr(0, shareEnd), path.substr(shareEnd, 1), path.substr(shareEnd + 1)};
        }
        return {{}, path.substr(0, 1), path.substr(1)};
    }
    if (path.size() >= 2 && path[1] == ':') {
        const auto remainder = path.substr(2);
        const auto count     = !remainder.empty() && IsSeparator(remainder.front()) ? 1 : 0;
        return {path.substr(0, 2), remainder.substr(0, count), remainder.substr(count)};
    }
#else
    if (path.starts_with('/')) {
        const auto count = path.starts_with("//") && !path.starts_with("///") ? 2 : 1;
        return {{}, path.substr(0, count), path.substr(count)};
    }
#endif
    return {{}, {}, path};
}

/**
 * @brief Determine if the root is complete for the host platform.
 * @param root Parsed path.
 * @return True for a POSIX root, a Windows rooted drive, or a Windows double separator prefix.
 */
bool IsAbsolute(const Root& root) noexcept {
#ifdef _WIN32
    return !root.drive_.empty() && (IsSeparator(root.drive_.front()) || !root.root_.empty());
#else
    return !root.root_.empty();
#endif
}

/**
 * @brief Convert path text to native code units.
 * @param text Borrowed path text.
 * @return Native path.
 */
std::filesystem::path MakeNative(std::string_view text) {
#ifdef _WIN32
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size()));
#else
    return std::filesystem::path(text);
#endif
}

/**
 * @brief Avoid rebuilding already-native paths.
 * @param argument Borrowed path.
 * @param scratch Storage for any conversion.
 * @return Native path.
 */
const std::filesystem::path& BorrowNative(PathView argument, std::filesystem::path& scratch) {
    if (const auto* native = argument.GetNativePath()) {
        return *native;
    }
    scratch = MakeNative(argument.GetText());
    return scratch;
}

/**
 * @brief Encode filesystem code units to the public result format.
 * @param path Native path.
 * @return Owned narrow spelling.
 */
std::string EncodeNative(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
#else
    return path.native();
#endif
}

}  // namespace XOS::Common::Path::Detail

namespace XOS::Common::Path {
namespace {

using namespace Detail;

/**
 * @brief Find directory and final-name spans without allocating either string.
 * @param path Borrowed path text.
 * @return Directory and final name.
 */
std::pair<std::string_view, std::string_view> SplitViews(std::string_view path) noexcept {
#ifdef _WIN32
    const auto root  = ParseRoot(path);
    auto       head  = root.drive_.size() + root.root_.size();
    const auto slash = root.tail_.find_last_of(kSeparators);
    if (slash == path.npos) {
        return {path.substr(0, head), root.tail_};
    }
    head += slash + 1;
    const auto trimmed = root.tail_.substr(0, slash + 1).find_last_not_of(kSeparators);
    const auto keep    = trimmed == path.npos ? 0 : trimmed + 1;
    return {path.substr(0, root.drive_.size() + root.root_.size() + keep), path.substr(head)};
#else
    const auto head    = path.find_last_of('/') + 1;
    const auto dir     = path.substr(0, head);
    const auto trimmed = dir.find_last_not_of('/');
    return {trimmed == dir.npos ? dir : dir.substr(0, trimmed + 1), path.substr(head)};
#endif
}

/**
 * @brief Compare components under host case rules.
 * @param first First spelling.
 * @param second Second spelling.
 * @return True if both spellings match.
 */
bool EqualComponent(std::string_view first, std::string_view second) {
#ifdef _WIN32
    return first == second || NormCase(first) == NormCase(second);
#else
    return first == second;
#endif
}

/**
 * @brief Get path components excluding redundant separators and dot components.
 * @param tail Path text after its root.
 * @param normalize Whether to collapse parent pairs.
 * @param rooted Whether unmatched parents stop at the root.
 * @return Borrowed component views.
 */
std::vector<std::string_view> Components(std::string_view tail, bool normalize, bool rooted) {
    std::vector<std::string_view> components;
    while (!tail.empty()) {
        const auto end  = tail.find_first_of(kSeparators);
        const auto part = tail.substr(0, end);
        if (part == ".." && normalize) {
            if (!components.empty() && components.back() != "..") {
                components.pop_back();
            } else if (!rooted) {
                components.push_back(part);
            }
        } else if (!part.empty() && part != ".") {
            components.push_back(part);
        }
        if (end == tail.npos) {
            break;
        }
        tail.remove_prefix(end + 1);
    }
    return components;
}

/**
 * @brief Write adjacent components into an owned path result.
 * @param output Result with its root already written.
 * @param components Components sharing the same grammar.
 */
void AppendComponents(std::string& output, std::span<const std::string_view> components) {
    if (!components.empty()) {
        output.append(components.front());
        for (const auto component : components.subspan(1)) {
            output.push_back(kSeparator);
            output.append(component);
        }
    }
}

/**
 * @brief Match components until the first disagreement.
 * @param first First sequence.
 * @param second Second sequence.
 * @return Count of matching leading components.
 */
std::size_t SharedLength(
    std::span<const std::string_view> first,
    std::span<const std::string_view> second) {
    std::size_t count = 0;
    while (count < std::min(first.size(), second.size()) &&
           EqualComponent(first[count], second[count])) {
        ++count;
    }
    return count;
}

/**
 * @brief Retreat from a byte offset only when it splits a complete UTF-8 scalar.
 * @param spelling Original path, which may contain individual malformed bytes.
 * @param end Offset between bytes, at or before the end of the spelling.
 * @return Byte offset at a scalar or raw-byte boundary.
 */
std::size_t PrefixBoundary(std::string_view spelling, std::size_t end) noexcept {
    const auto continuation = [](char byte) {
        return (static_cast<unsigned char>(byte) & 0xc0U) == 0x80U;
    };
    if (end == spelling.size() || !continuation(spelling[end])) {
        return end;
    }

    // A UTF-8 scalar can have at most three continuation bytes.
    auto begin = end;
    while (begin > 0 && end - begin < 3 && continuation(spelling[begin])) {
        --begin;
    }
    auto remaining = spelling.substr(begin);
    if (ConsumeUtf8(remaining) && spelling.size() - remaining.size() > end) {
        return begin;
    }
    return end;
}

}  // namespace

/**
 * @brief Split the directory portion from the final file name.
 * @param path Original spelling.
 * @return Owned directory and file name.
 */
Parts Split(PathView path) {
    const Text text(path);
    const auto [directory, name] = SplitViews(text.Get());
    return {std::string(directory), std::string(name)};
}

/**
 * @brief Read the Windows drive without altering the remainder.
 * @param path Original spelling.
 * @return Owned drive and remainder.
 */
Parts SplitDrive(PathView path) {
    const Text text(path);
    const auto drive = ParseRoot(text.Get()).drive_;
    return {std::string(drive), std::string(text.Get().substr(drive.size()))};
}

/**
 * @brief Read the exact root pieces.
 * @param path Original spelling.
 * @return Owned drive, root and tail.
 */
RootParts SplitRoot(PathView path) {
    const Text text(path);
    const auto [drive, root, tail] = ParseRoot(text.Get());
    return {std::string(drive), std::string(root), std::string(tail)};
}

/**
 * @brief Split the final non-leading dot after the last separator.
 * @param path Original spelling.
 * @return Owned stem and extension.
 */
Parts SplitExt(PathView path) {
    const Text text(path);
    const auto input = text.Get();
    const auto start = input.find_last_of(kSeparators) + 1;
    const auto dot   = input.rfind('.');
    if (dot != input.npos && dot > start &&
        input.substr(start, dot - start).find_first_not_of('.') != input.npos) {
        return {std::string(input.substr(0, dot)), std::string(input.substr(dot))};
    }
    return {std::string(input), {}};
}

/**
 * @brief Copy the final component.
 * @param path Original spelling.
 * @return Final name without a separator.
 */
std::string BaseName(PathView path) {
    const Text text(path);
    return std::string(SplitViews(text.Get()).second);
}

/**
 * @brief Copy the directory component.
 * @param path Original spelling.
 * @return Directory with trailing non-root separators removed.
 */
std::string DirName(PathView path) {
    const Text text(path);
    return std::string(SplitViews(text.Get()).first);
}

/**
 * @brief Join path spellings, resetting the accumulated output on a new absolute part.
 * @param first Initial path.
 * @param rest Later path segments.
 * @return Combined path with the original spelling of retained parts.
 */
std::string Join(PathView first, std::span<const PathView> rest) {
    const Text  initial(first);
    std::string output(initial.Get());
#ifdef _WIN32
    auto root      = ParseRoot(output);
    auto driveSize = root.drive_.size();
    auto rootSize  = root.root_.size();
    for (const auto part : rest) {
        const Text spelling(part);
        const auto next = ParseRoot(spelling.Get());
        if (!next.root_.empty()) {
            if (!next.drive_.empty()) {
                output.assign(next.drive_);
                driveSize = next.drive_.size();
            } else {
                output.resize(driveSize);
            }
            output.append(next.root_);
            rootSize = next.root_.size();
        } else if (
            !next.drive_.empty() &&
            !EqualComponent(next.drive_, std::string_view(output).substr(0, driveSize))) {
            output.assign(next.drive_);
            driveSize = next.drive_.size();
            rootSize  = 0;
        } else {
            if (!next.drive_.empty()) {
                output.replace(0, driveSize, next.drive_);
                driveSize = next.drive_.size();
            }
            if (output.size() > driveSize + rootSize && !IsSeparator(output.back())) {
                output.push_back(kSeparator);
            }
            if (!next.tail_.empty() && driveSize && !rootSize && output.size() == driveSize &&
                IsSeparator(output.front()) && !IsSeparator(output.back())) {
                output.push_back(kSeparator);
                rootSize = 1;
            }
        }
        output.append(next.tail_);
    }
#else
    for (const auto part : rest) {
        const Text spelling(part);
        if (spelling.Get().starts_with('/')) {
            output.assign(spelling.Get());
            continue;
        }
        if (!output.empty() && output.back() != '/') {
            output.push_back('/');
        }
        output.append(spelling.Get());
    }
#endif
    return output;
}

/**
 * @brief Test the host's absolute-path syntax.
 * @param path Original spelling.
 * @return True for an absolute argument.
 */
bool IsAbs(PathView path) {
    const Text text(path);
    return IsAbsolute(ParseRoot(text.Get()));
}

/**
 * @brief Normalize separators and remove syntactic dot components.
 * @param path Original spelling.
 * @return Normalized string without accessing the filesystem.
 */
std::string NormPath(PathView path) {
    const Text text(path);
    const auto [drive, root, tail] = ParseRoot(text.Get());
    std::string output(drive);
    output.append(root);
#ifdef _WIN32
    std::replace(output.begin(), output.end(), '/', '\\');
#endif
    AppendComponents(output, Components(tail, true, !root.empty()));
    return output.empty() ? "." : std::move(output);
}

/**
 * @brief Normalize inputs for lexical comparisons on the current host.
 * @param path Original spelling.
 * @return Case and separator normalized text.
 */
std::string NormCase(PathView path) {
    const Text text(path);
#ifdef _WIN32
    auto spelling = std::string(text.Get());
    std::replace(spelling.begin(), spelling.end(), '/', '\\');
    if (IsAscii(spelling) || !IsValidUtf8(spelling)) {
        LowerAsciiInPlace(spelling);
        return spelling;
    }
    const auto  wide  = MakeNative(spelling);
    const auto& units = wide.native();
    if (units.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        const auto length = static_cast<int>(units.size());
        const auto size   = LCMapStringEx(
            LOCALE_NAME_INVARIANT,
            LCMAP_LOWERCASE,
            units.data(),
            length,
            nullptr,
            0,
            nullptr,
            nullptr,
            0);
        if (size > 0) {
            std::wstring lowered(static_cast<std::size_t>(size), L'\0');
            if (LCMapStringEx(
                    LOCALE_NAME_INVARIANT,
                    LCMAP_LOWERCASE,
                    units.data(),
                    length,
                    lowered.data(),
                    size,
                    nullptr,
                    nullptr,
                    0)) {
                return EncodeNative(std::filesystem::path(std::move(lowered)));
            }
        }
    }
    LowerAsciiInPlace(spelling);
    return spelling;
#else
    return std::string(text.Get());
#endif
}

/**
 * @brief Recognize reserved Windows device names and disallowed path characters.
 * @param path Borrowed path.
 * @return True when a name component is reserved.
 */
bool IsReserved(PathView path) {
#ifdef _WIN32
    const Text text(path);
    const auto tail  = NormCase(ParseRoot(text.Get()).tail_);
    auto       names = std::string_view(tail);
    while (!names.empty()) {
        const auto end  = names.find(kSeparator);
        const auto name = names.substr(0, end);
        if (!name.empty() && name != "." && name != "..") {
            if (name.ends_with('.') || name.ends_with(' ') ||
                name.find_first_of("\"*:<>?|") != name.npos ||
                std::any_of(name.begin(), name.end(), [](char value) {
                    return static_cast<unsigned char>(value) < 32;
                })) {
                return true;
            }
            const auto prefix = name.substr(0, name.find('.'));
            const auto stem   = prefix.substr(0, prefix.find_last_not_of(' ') + 1);
            if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
                stem == "conin$" || stem == "conout$") {
                return true;
            }
            if (stem.starts_with("com") || stem.starts_with("lpt")) {
                const auto number = stem.substr(3);
                if ((number.size() == 1 && number.front() >= '1' && number.front() <= '9') ||
                    number == "¹" || number == "²" || number == "³") {
                    return true;
                }
            }
        }
        if (end == names.npos) {
            break;
        }
        names.remove_prefix(end + 1);
    }
#else
    static_cast<void>(path);
#endif
    return false;
}

/**
 * @brief Resolve the path spelling against the current directory.
 * @param path Original spelling.
 * @return Normalized absolute path or system error.
 */
PathResult<std::string> AbsPath(PathView path) {
    using Return = PathResult<std::string>;
    const Text text(path);
#ifdef _WIN32
    if (!HasNul(text.Get())) {
        const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
        try {
            std::filesystem::path scratch;
            const auto&           native =
                text.Get().empty() ? (scratch = L".") : BorrowNative(path, scratch);
            std::wstring full(260, L'\0');
            for (;;) {
                const auto size = GetFullPathNameW(
                    native.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
                if (!size) {
                    return Return::Failure(WinError(GetLastError()));
                }
                if (size < full.size()) {
                    full.resize(size);
                    return Return::Success(EncodeNative(std::filesystem::path(std::move(full))));
                }
                full.resize(size);
            }
        } catch (const std::filesystem::filesystem_error& error) {
            return Return::Failure(error.code());
        }
    }
#endif
    if (IsAbsolute(ParseRoot(text.Get()))) {
        return Return::Success(NormPath(text.Get()));
    }
#ifdef __wasi__
    return Return::Failure(std::make_error_code(std::errc::operation_not_supported));
#else
    std::error_code          error;
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    const auto               current = std::filesystem::current_path(error);
    if (error) {
        return Return::Failure(error);
    }
    return Return::Success(NormPath(Join(current, text.Get())));
#endif
}

/**
 * @brief Compute an absolute lexical comparison and express it relative to another path.
 * @param path Destination.
 * @param start Starting point.
 * @return Relative path or a path error.
 */
PathResult<std::string> RelPath(PathView path, PathView start) {
    using Return = PathResult<std::string>;
    const Text text(path);
    if (text.Get().empty()) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto target = AbsPath(text.Get());
    if (!target) {
        return Return::Failure(target.GetError());
    }
    const auto origin = AbsPath(start);
    if (!origin) {
        return Return::Failure(origin.GetError());
    }
    const auto targetRoot = ParseRoot(target.GetValue());
    const auto originRoot = ParseRoot(origin.GetValue());
    if (!EqualComponent(targetRoot.drive_, originRoot.drive_)) {
        return Return::Failure(std::make_error_code(std::errc::cross_device_link));
    }
    const auto  to     = Components(targetRoot.tail_, false, false);
    const auto  from   = Components(originRoot.tail_, false, false);
    const auto  shared = SharedLength(to, from);
    std::string output;
    for (auto count = shared; count < from.size(); ++count) {
        if (!output.empty()) {
            output.push_back(kSeparator);
        }
        output.append("..");
    }
    if (shared < to.size() && !output.empty()) {
        output.push_back(kSeparator);
    }
    AppendComponents(output, std::span(to).subspan(shared));
    return Return::Success(output.empty() ? "." : std::move(output));
}

/**
 * @brief Compute a common lexical prefix at component boundaries.
 * @param paths Input path arguments.
 * @return Shared path or an input error.
 */
PathResult<std::string> CommonPath(std::span<const PathView> paths) {
    using Return = PathResult<std::string>;
    if (paths.empty()) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const Text first(paths.front());
    const auto root   = ParseRoot(first.Get());
    auto       shared = Components(root.tail_, false, false);
    for (const auto path : paths.subspan(1)) {
        const Text next(path);
        const auto other = ParseRoot(next.Get());
        if (!EqualComponent(root.drive_, other.drive_)) {
            return Return::Failure(std::make_error_code(std::errc::cross_device_link));
        }
        if (root.root_.empty() != other.root_.empty()) {
            return Return::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        if (!shared.empty()) {
            shared.resize(SharedLength(shared, Components(other.tail_, false, false)));
        }
    }
    std::string output(root.drive_);
    if (!root.root_.empty()) {
        output.push_back(kSeparator);
    }
#ifdef _WIN32
    std::replace(output.begin(), output.end(), '/', '\\');
#endif
    AppendComponents(output, shared);
    return Return::Success(std::move(output));
}

/**
 * @brief Find matching text, preserving UTF-8 character boundaries for valid text.
 * @param paths Input path arguments.
 * @return Longest shared text.
 */
std::string CommonPrefix(std::span<const PathView> paths) {
    if (paths.empty()) {
        return {};
    }
    const Text first(paths.front());
    const auto original = first.Get();
    auto       prefix   = original;
    for (const auto path : paths.subspan(1)) {
        const Text text(path);
        const auto next   = text.Get();
        const auto match  = std::mismatch(prefix.begin(), prefix.end(), next.begin(), next.end());
        const auto length = static_cast<std::size_t>(match.first - prefix.begin());
        // Check both spellings so mixed Unicode and raw bytes are independent of input order.
        prefix = prefix.substr(
            0, std::min(PrefixBoundary(original, length), PrefixBoundary(next, length)));
        if (prefix.empty()) {
            break;
        }
    }
    return std::string(prefix);
}

}  // namespace XOS::Common::Path
