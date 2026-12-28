/**
 * @file search.cc
 * @brief Filters and orders checked workspace entries.
 */

#include "search.h"
#include "platform/native.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <string_view>
#include <utility>

namespace XOS::Detail {

namespace {
/**
 * @brief Native code units used by filename and extension matching.
 */
using Unit = std::filesystem::path::value_type;
using View = std::basic_string_view<Unit>;

/**
 * @brief Fold ASCII letters without changing filesystem bytes outside ASCII.
 * @param unit Native filename unit.
 * @param sensitive Preserve exact spelling when true.
 * @return Comparable code unit.
 */
[[nodiscard]] Unit Fold(Unit unit, bool sensitive) noexcept {
    return !sensitive && unit >= 'A' && unit <= 'Z' ? static_cast<Unit>(unit + ('a' - 'A')) : unit;
}

/**
 * @brief Match a glob without recursion or regular expression compilation.
 * @param name Native filename.
 * @param pattern Glob with star and question-mark wildcards.
 * @param sensitive Use exact native units when true.
 * @return True for a full match.
 */
[[nodiscard]] bool MatchesName(View name, View pattern, bool sensitive) noexcept {
    if (pattern.empty()) {
        return true;
    }

    /*
     * Retry the most recent star with one additional input unit after a mismatch.
     */
    std::size_t i = 0, j = 0, star = View::npos, retry = 0;
    while (i < name.size()) {
        if (j < pattern.size() && pattern[j] == '*') {
            star  = j++;
            retry = i;
        } else if (
            j < pattern.size() &&
            (pattern[j] == '?' || Fold(name[i], sensitive) == Fold(pattern[j], sensitive))) {
            ++i;
            ++j;
        } else if (star != View::npos) {
            j = star + 1;
            i = ++retry;
        } else {
            return false;
        }
    }
    while (j < pattern.size() && pattern[j] == '*') {
        ++j;
    }
    return j == pattern.size();
}

/**
 * @brief Apply the kind, filename, byte range and extension predicates.
 * @param info Observed metadata.
 * @param options Borrowed search criteria.
 * @return True for an entry that belongs in the result.
 */
[[nodiscard]] bool MatchesEntry(
    const WorkspaceFileInfo&      info,
    const WorkspaceSearchOptions& options) {
    if (!MatchesName(info.name_.native(), options.pattern_.native(), options.case_sensitive_)) {
        return false;
    }
    if (info.type_ == std::filesystem::file_type::directory) {
        return options.include_directories_ && options.extensions_.empty() && !options.min_size_ &&
               !options.max_size_;
    }
    if (!options.include_files_ || (options.min_size_ && info.size_ < *options.min_size_) ||
        (options.max_size_ && info.size_ > *options.max_size_)) {
        return false;
    }

    /*
     * Extension filters are literal even if they contain glob characters.
     */
    for (const auto& extension : options.extensions_) {
        if (std::ranges::equal(
                info.extension_.native(), extension.native(), [&options](Unit left, Unit right) {
                    return Fold(left, options.case_sensitive_) ==
                           Fold(right, options.case_sensitive_);
                })) {
            return true;
        }
    }
    return options.extensions_.empty();
}

/**
 * @brief Compare just the primary ordering field.
 * @param left Left entry.
 * @param right Right entry.
 * @param key Selected sort key.
 * @return Negative, zero or positive ordering sign.
 */
[[nodiscard]] int
CompareEntries(const WorkspaceFileInfo& left, const WorkspaceFileInfo& right, WorkspaceSort key) {
    switch (key) {
    case WorkspaceSort::NAME: return left.name_.compare(right.name_);
    case WorkspaceSort::SIZE: return (left.size_ > right.size_) - (left.size_ < right.size_);
    case WorkspaceSort::MODIFIED:
        return (left.modified_time_ > right.modified_time_) -
               (left.modified_time_ < right.modified_time_);
    default: return left.relative_path_.compare(right.relative_path_);
    }
}
}

/**
 * @brief Prune hidden and deep branches before opening children.
 * @param space Workspace bound for the duration of traversal.
 * @param path Relative starting directory.
 * @param options Borrowed selection rules.
 * @return Sorted page or a validation or traversal error.
 * @throws std::bad_alloc If traversal or result storage cannot be allocated.
 */
Workspace::Result<std::vector<WorkspaceFileInfo>> SearchEntries(
    const Workspace&              space,
    const Workspace::Path&        path,
    const WorkspaceSearchOptions& options) {
    /*
     * Reject contradictory ranges before enumerating any names.
     */
    using Matches = Workspace::Result<std::vector<WorkspaceFileInfo>>;
    if (options.min_size_ && options.max_size_ && *options.min_size_ > *options.max_size_) {
        return Matches::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    switch (options.sort_by_) {
    case WorkspaceSort::PATH:
    case WorkspaceSort::NAME:
    case WorkspaceSort::SIZE:
    case WorkspaceSort::MODIFIED: break;
    default:                      {
        return Matches::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    }
    const auto root = space.GetDirectoryInfo(path);
    if (!root) {
        return Matches::Failure(root.GetError());
    }
    std::vector<WorkspaceFileInfo> results;
    if (!options.max_depth_ || !options.limit_) {
        return Matches::Success(std::move(results));
    }

    /*
     * Break ties by path to make page boundaries stable across filesystem iteration orders.
     */
    const auto precedes = [&options](const auto& left, const auto& right) {
        const auto order = CompareEntries(left, right, options.sort_by_);
        if (order == 0) {
            return left.relative_path_ < right.relative_path_;
        }
        return options.descending_ ? order > 0 : order < 0;
    };

    /*
     * Keep only the prefix ending with this page. Saturate the addition to cover
     * unbounded queries and offsets near the largest representable size.
     */
    constexpr auto kMaximum = (std::numeric_limits<std::size_t>::max)();
    const auto     keep =
        options.limit_ > kMaximum - options.offset_ ? kMaximum : options.offset_ + options.limit_;
    const auto base = space.GetRoot();

    /*
     * Disable recursion before incrementing the iterator. A failed filename filter on
     * a directory does not hide descendants with different names.
     */
    std::error_code                                     error;
    std::filesystem::recursive_directory_iterator       it(root.GetValue().absolute_path_, error);
    const std::filesystem::recursive_directory_iterator end;
    while (!error && it != end) {
        const auto type = WorkspaceNative::EntryType(it->path());
        if (!type) {
            return Matches::Failure(type.GetError());
        }
        if (type.GetValue() != std::filesystem::file_type::directory &&
            type.GetValue() != std::filesystem::file_type::regular) {
            it.disable_recursion_pending();
            it.increment(error);
            continue;
        }

        /*
         * A fresh checked lookup supplies the same fields as a direct metadata query.
         */
        auto current = space.GetFileInfo(it->path().lexically_relative(base));
        if (!current) {
            return Matches::Failure(current.GetError());
        }
        auto&      info   = current.GetValue();
        const bool hidden = !options.include_hidden_ && info.hidden_;
        if (hidden || !options.recursive_ ||
            static_cast<std::size_t>(it.depth()) + 1 >= options.max_depth_) {
            it.disable_recursion_pending();
        }
        if (!hidden && MatchesEntry(info, options)) {
            /*
             * Once full, retain a candidate only if it precedes the current worst entry.
             */
            if (results.size() < keep) {
                results.push_back(std::move(info));
                if (results.size() == keep) {
                    std::make_heap(results.begin(), results.end(), precedes);
                }
            } else if (precedes(info, results.front())) {
                std::pop_heap(results.begin(), results.end(), precedes);
                results.back() = std::move(info);
                std::push_heap(results.begin(), results.end(), precedes);
            }
        }
        it.increment(error);
    }
    if (error) {
        return Matches::Failure(error);
    }

    /*
     * A full retained prefix is already a heap. Shorter and unlimited results
     * have never needed heap maintenance.
     */
    if (results.size() == keep) {
        std::sort_heap(results.begin(), results.end(), precedes);
    } else {
        std::sort(results.begin(), results.end(), precedes);
    }
    const auto skip = std::min(options.offset_, results.size());
    if (skip == results.size()) {
        return Matches::Success(std::vector<WorkspaceFileInfo>{});
    }

    /*
     * Avoid retaining storage for a large skipped prefix in a small returned page.
     */
    if (skip > results.size() / 2) {
        return Matches::Success(std::vector<WorkspaceFileInfo>(
            std::make_move_iterator(results.begin() + skip),
            std::make_move_iterator(results.end())));
    }
    results.erase(results.begin(), results.begin() + skip);
    return Matches::Success(std::move(results));
}

}
