/**
 * @file dir-cmp.cc
 * @brief Builds directory comparison groups and bounded recursive reports.
 */

#include "dir-cmp.h"
#include "../util.h"
#include "../../functional/scope-exit.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <algorithm>
#include <iomanip>
#include <new>
#include <set>

namespace XOS::Common::FileCmp {
namespace {

using NativePath   = std::filesystem::path;
using NativeType   = std::filesystem::file_type;
using Directory    = Path::PathResult<DirCmp>;
using IdentityPair = std::pair<std::array<std::uint64_t, 3>, std::array<std::uint64_t, 3>>;

/**
 * @brief Collect visible immediate directory entries in filename order.
 * @param path Directory to enumerate.
 * @param exclude Filter applied to immediate names.
 * @param output Owned storage receiving the names.
 * @return Empty code or the iteration error.
 */
std::error_code
List(const NativePath& path, const std::set<NativePath>& exclude, std::vector<NativePath>& output) {
    std::error_code                     error;
    std::filesystem::directory_iterator entry(path, error);
    for (; !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        const auto name = entry->path().filename();
        if (!exclude.contains(name)) {
            output.push_back(name);
        }
    }
    if (!error) {
        std::sort(output.begin(), output.end());
    }
    return error;
}

/**
 * @brief Split sorted directory entries by exact filename in one merge.
 * @param lists Sorted input lists and initially empty classification lists.
 */
void MatchExactNames(DirLists& lists) {
    auto left  = lists.left_list_.begin();
    auto right = lists.right_list_.begin();
    while (left != lists.left_list_.end() && right != lists.right_list_.end()) {
        const auto order = left->compare(*right);
        if (order < 0) {
            lists.left_only_.push_back(*left++);
        } else if (order > 0) {
            lists.right_only_.push_back(*right++);
        } else {
            lists.common_.push_back(*left++);
            ++right;
        }
    }
    lists.left_only_.insert(lists.left_only_.end(), left, lists.left_list_.end());
    lists.right_only_.insert(lists.right_only_.end(), right, lists.right_list_.end());
}

#ifdef _WIN32
/**
 * @brief Match remaining case variants without pairing a file more than once.
 * @param lists Results of exact matching.
 * @param rightNames Mapping from left names to their case-adjusted right names.
 */
void MatchFoldedNames(DirLists& lists, std::map<NativePath, NativePath>& rightNames) {
    if (lists.left_only_.empty() || lists.right_only_.empty()) {
        return;
    }
    std::multimap<std::string, std::size_t, std::less<>> rightIndex;
    for (std::size_t index = 0; index < lists.right_only_.size(); ++index) {
        rightIndex.emplace(Path::NormCase(lists.right_only_[index]), index);
    }
    std::vector<bool> paired(lists.right_only_.size());
    std::erase_if(lists.left_only_, [&](const NativePath& name) {
        const auto match = rightIndex.find(Path::NormCase(name));
        if (match == rightIndex.end()) {
            return false;
        }
        const auto index = match->second;
        rightNames.emplace(name, lists.right_only_[index]);
        lists.common_.push_back(name);
        paired[index] = true;
        rightIndex.erase(match);
        return true;
    });
    auto keep = lists.right_only_.begin();
    for (std::size_t index = 0; index < paired.size(); ++index) {
        if (!paired[index]) {
            auto entry = lists.right_only_.begin() + static_cast<std::ptrdiff_t>(index);
            if (keep != entry) {
                *keep = std::move(*entry);
            }
            ++keep;
        }
    }
    lists.right_only_.erase(keep, lists.right_only_.end());
    std::sort(lists.common_.begin(), lists.common_.end());
}
#endif

/**
 * @brief Write a nonempty group, quoting its filename spellings.
 * @param output Borrowed report stream.
 * @param label Group heading.
 * @param names Names to display.
 */
void WriteGroup(std::ostream& output, std::string_view label, std::span<const NativePath> names) {
    if (names.empty()) {
        return;
    }
    output << label << " [";
    bool first = true;
    for (const auto& name : names) {
        if (!std::exchange(first, false)) {
            output << ", ";
        }
        output << std::quoted(Path::Detail::EncodeNative(name));
    }
    output << "]\n";
}

/**
 * @brief Write comparison reports within a bounded common-directory traversal.
 * @param comparison Current directory pair.
 * @param output Report stream.
 * @param remaining Levels still allowed below this pair.
 * @param active Identity pairs on the current branch.
 * @param requireComplete Report a depth limit as an error for full traversal.
 * @return Empty code or a filesystem, cycle, or output error.
 */
std::error_code WriteClosure(
    const DirCmp&              comparison,
    std::ostream&              output,
    std::size_t                remaining,
    std::vector<IdentityPair>& active,
    bool                       requireComplete) {
    const auto left  = Path::Stat(comparison.Left());
    const auto right = Path::Stat(comparison.Right());
    if (!left || !right) {
        return left ? right.GetError() : left.GetError();
    }
    const IdentityPair key{left.GetValue().identity_, right.GetValue().identity_};
    if (std::find(active.begin(), active.end(), key) != active.end()) {
        return std::make_error_code(std::errc::too_many_symbolic_link_levels);
    }
    active.push_back(key);
    const ScopeExit pop([&active]() noexcept { active.pop_back(); });
    if (const auto error = comparison.Report(output)) {
        return error;
    }
    if (remaining == 0) {
        return requireComplete && !comparison.Lists().common_dirs_.empty()
                   ? std::make_error_code(std::errc::value_too_large)
                   : std::error_code{};
    }
    for (const auto& name : comparison.Lists().common_dirs_) {
        const auto child = comparison.Subdir(name);
        if (!child) {
            return child.GetError();
        }
        try {
            output.put('\n');
        } catch (const std::bad_alloc&) {
            throw;
        } catch (...) {
            return std::make_error_code(std::errc::io_error);
        }
        if (!output) {
            return std::make_error_code(std::errc::io_error);
        }
        if (const auto error =
                WriteClosure(child.GetValue(), output, remaining - 1, active, requireComplete)) {
            return error;
        }
    }
    return {};
}

}  // namespace

/**
 * @brief Take ownership of two directory paths for comparison.
 * @param left Left native directory.
 * @param right Right native directory.
 * @param options Shared settings for this comparison and its children.
 */
DirCmp::DirCmp(NativePath left, NativePath right, std::shared_ptr<const DirOptions> options)
    : left_(std::move(left)), right_(std::move(right)), options_(std::move(options)) {
}

/**
 * @brief Prepare a comparison by validating and listing both directories.
 * @param left Left directory path.
 * @param right Right directory path.
 * @param options Settings copied once.
 * @return Classified comparison or a path error.
 */
Directory DirCmp::Create(Path::PathView left, Path::PathView right, const DirOptions& options) {
    try {
        NativePath  a, b;
        const auto& first  = Path::Detail::BorrowNative(left, a);
        const auto& second = Path::Detail::BorrowNative(right, b);
        if (!IsValidFilePath(first) || !IsValidFilePath(second)) {
            return Directory::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        DirCmp     comparison(first, second, std::make_shared<const DirOptions>(options));
        const auto error = comparison.Classify();
        return error ? Directory::Failure(error) : Directory::Success(std::move(comparison));
    } catch (const std::filesystem::filesystem_error& error) {
        return Directory::Failure(error.code());
    }
}

/**
 * @brief Combine name listings and classify common entries using stat metadata.
 * @return Empty code or a directory enumeration error.
 */
std::error_code DirCmp::Classify() {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    std::set<NativePath>     exclude(options_->hide_.begin(), options_->hide_.end());
    if (options_->ignore_) {
        exclude.insert(options_->ignore_->begin(), options_->ignore_->end());
    } else {
        for (const auto name : kDefaultIgnores) {
            exclude.emplace(name);
        }
    }
    if (const auto error = List(left_, exclude, lists_.left_list_)) {
        return error;
    }
    if (const auto error = List(right_, exclude, lists_.right_list_)) {
        return error;
    }

    MatchExactNames(lists_);
#ifdef _WIN32
    MatchFoldedNames(lists_, right_names_);
#endif
    for (const auto& name : lists_.common_) {
        const auto first  = Path::Stat(left_ / name);
        const auto second = Path::Stat(right_ / RightName(name));
        if (!first || !second || first.GetValue().type_ != second.GetValue().type_) {
            lists_.common_funny_.push_back(name);
        } else if (first.GetValue().type_ == NativeType::directory) {
            lists_.common_dirs_.push_back(name);
        } else if (first.GetValue().type_ == NativeType::regular) {
            lists_.common_files_.push_back(name);
        } else {
            lists_.common_funny_.push_back(name);
        }
    }
    return {};
}

/**
 * @brief Return the exact matching name in the right directory.
 * @param name Name from the left listing.
 * @return Stored alternative spelling or the borrowed left name.
 */
const NativePath& DirCmp::RightName(const NativePath& name) const {
    const auto actual = right_names_.find(name);
    return actual == right_names_.end() ? name : actual->second;
}

/**
 * @brief Borrow the left directory.
 * @return Path stored in this comparison.
 */
const NativePath& DirCmp::Left() const noexcept {
    return left_;
}

/**
 * @brief Borrow the right directory.
 * @return Path stored in this comparison.
 */
const NativePath& DirCmp::Right() const noexcept {
    return right_;
}

/**
 * @brief Borrow the visible names and their classifications.
 * @return Immutable comparison lists.
 */
const DirLists& DirCmp::Lists() const noexcept {
    return lists_;
}

/**
 * @brief Compare each common regular file using the selected shallow or full mode.
 * @return Grouped equality, differences and inaccessible files.
 */
FileGroups DirCmp::CompareFiles() const {
    FileGroups groups;
    for (const auto& name : lists_.common_files_) {
        const auto comparison = Cmp(left_ / name, right_ / RightName(name), options_->shallow_);
        auto&      group = comparison ? (comparison.GetValue() ? groups.match_ : groups.mismatch_)
                                      : groups.errors_;
        group.push_back(name);
    }
    return groups;
}

/**
 * @brief Compare one existing common child and inherit the same settings.
 * @param name A common directory name.
 * @return Child comparison or an error.
 */
Directory DirCmp::Subdir(Path::PathView name) const {
    try {
        NativePath  scratch;
        const auto& native = Path::Detail::BorrowNative(name, scratch);
        if (!std::binary_search(lists_.common_dirs_.begin(), lists_.common_dirs_.end(), native)) {
            return Directory::Failure(std::make_error_code(std::errc::no_such_file_or_directory));
        }
        DirCmp     child(left_ / native, right_ / RightName(native), options_);
        const auto error = child.Classify();
        return error ? Directory::Failure(error) : Directory::Success(std::move(child));
    } catch (const std::filesystem::filesystem_error& error) {
        return Directory::Failure(error.code());
    }
}

/**
 * @brief Build a name-to-comparison mapping for immediate common children.
 * @return Child comparisons or a directory enumeration error.
 */
Path::PathResult<std::map<NativePath, DirCmp>> DirCmp::Subdirectories() const {
    using Return = Path::PathResult<std::map<NativePath, DirCmp>>;
    std::map<NativePath, DirCmp> children;
    for (const auto& name : lists_.common_dirs_) {
        auto child = Subdir(name);
        if (!child) {
            return Return::Failure(child.GetError());
        }
        children.emplace(name, std::move(child).GetValue());
    }
    return Return::Success(std::move(children));
}

/**
 * @brief Print immediate differences and common-file outcomes.
 * @param output Stream that receives the report.
 * @return Empty status or an output error.
 */
std::error_code DirCmp::Report(std::ostream& output) const {
    const auto files = CompareFiles();
    try {
        output << "diff " << Path::Detail::EncodeNative(left_) << ' '
               << Path::Detail::EncodeNative(right_) << '\n';
        WriteGroup(output, "Only on the left:", lists_.left_only_);
        WriteGroup(output, "Only on the right:", lists_.right_only_);
        WriteGroup(output, "Identical files:", files.match_);
        WriteGroup(output, "Differing files:", files.mismatch_);
        WriteGroup(output, "Trouble with common files:", files.errors_);
        WriteGroup(output, "Common subdirectories:", lists_.common_dirs_);
        WriteGroup(output, "Common funny cases:", lists_.common_funny_);
        return output ? std::error_code{} : std::make_error_code(std::errc::io_error);
    } catch (const std::bad_alloc&) {
        throw;
    } catch (...) {
        return std::make_error_code(std::errc::io_error);
    }
}

/**
 * @brief Report this directory pair and immediate common children.
 * @param output Stream that receives the reports.
 * @return Empty status or a traversal error.
 */
std::error_code DirCmp::ReportPartialClosure(std::ostream& output) const {
    std::vector<IdentityPair> active;
    return WriteClosure(*this, output, 1, active, false);
}

/**
 * @brief Recursively report common pairs with cycle and stack-depth checks.
 * @param output Stream that receives the reports.
 * @return Empty status or a traversal error.
 */
std::error_code DirCmp::ReportFullClosure(std::ostream& output) const {
    std::vector<IdentityPair> active;
    return WriteClosure(*this, output, 128, active, true);
}

}  // namespace XOS::Common::FileCmp
