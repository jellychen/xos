/**
 * @file filecmp.cc
 * @brief Compares file contents with bounded buffers and metadata-keyed caching.
 */

#include "compare.h"
#include "../file.h"
#include "../util.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <tuple>

namespace XOS::Common::FileCmp {
namespace {

using NativePath = std::filesystem::path;
using Match      = Path::PathResult<bool>;
using Signature  = std::tuple<std::array<std::uint64_t, 3>, std::uintmax_t, double, double>;
using Key        = std::pair<Signature, Signature>;

/**
 * @brief Bounded process-local cache for completed byte comparisons.
 */
struct Cache {
    /**
     * @brief Synchronizes reads, additions and clearing of cached comparisons.
     */
    std::mutex mutex_;

    /**
     * @brief File identity and metadata pairs mapped to equality.
     */
    std::map<Key, bool> entries_;
};

/**
 * @brief Obtain the shared cache used by file comparisons.
 * @return Cache owned for the lifetime of the process.
 */
Cache& Comparisons() {
    static Cache cache;
    return cache;
}

/**
 * @brief Form an identity and content-metadata signature.
 * @param info Snapshot of an open file.
 * @return Key component used to invalidate comparisons when the file changes.
 */
Signature Sign(const Path::FileStat& info) {
    return {info.identity_, info.size_, info.modification_time_, info.change_time_};
}

/**
 * @brief Compare bytes through two open handles and retain read errors.
 * @param left First file at its starting position.
 * @param right Second file at its starting position.
 * @return True for equal bytes, false for different content, or a read error.
 */
Match CompareBytes(File& left, File& right) {
    constexpr std::size_t            kChunk = 32 * 1024;
    std::array<std::uint8_t, kChunk> first;
    std::array<std::uint8_t, kChunk> second;
    for (;;) {
        const auto a = left.ReadBestEffort(first);
        if (a.error_) {
            return Match::Failure(a.error_);
        }
        const auto b = right.ReadBestEffort(second);
        if (b.error_) {
            return Match::Failure(b.error_);
        }
        if (a.bytes_ != b.bytes_ ||
            !std::equal(first.data(), first.data() + a.bytes_, second.data())) {
            return Match::Success(false);
        }
        if (a.bytes_ < kChunk) {
            return Match::Success(true);
        }
    }
}

/**
 * @brief Compare opened regular files and check for observable metadata changes during the read.
 * @param left First open owner.
 * @param right Second open owner.
 * @param useCache Whether metadata is sufficient to reuse a previous comparison.
 * @return Equality, a read failure, or a changed-during-read error.
 */
Match CompareOpenFiles(File& left, File& right, bool useCache) {
    const auto a = Path::Stat(left.GetNativeHandle());
    const auto b = Path::Stat(right.GetNativeHandle());
    if (!a || !b) {
        return Match::Failure(a ? b.GetError() : a.GetError());
    }
    if (a.GetValue().size_ != b.GetValue().size_) {
        return Match::Success(false);
    }
    const auto first  = Sign(a.GetValue());
    const auto second = Sign(b.GetValue());
    // A modified mapped page can contain new bytes without a new file timestamp.
    auto* const cache = useCache ? &Comparisons() : nullptr;
    Key         key;
    if (cache) {
        key = first < second ? Key{first, second} : Key{second, first};
        const std::lock_guard lock(cache->mutex_);
        const auto            found = cache->entries_.find(key);
        if (found != cache->entries_.end()) {
            return Match::Success(found->second);
        }
    }
    const auto result = CompareBytes(left, right);
    if (!result) {
        return result;
    }
    const auto checkedA = Path::Stat(left.GetNativeHandle());
    const auto checkedB = Path::Stat(right.GetNativeHandle());
    if (!checkedA || !checkedB) {
        return Match::Failure(checkedA ? checkedB.GetError() : checkedA.GetError());
    }
    if (Sign(checkedA.GetValue()) != first || Sign(checkedB.GetValue()) != second) {
        return Match::Failure(std::make_error_code(std::errc::resource_unavailable_try_again));
    }
    if (cache) {
        const std::lock_guard lock(cache->mutex_);
        if (cache->entries_.size() >= 100) {
            cache->entries_.clear();
        }
        cache->entries_.emplace(key, result.GetValue());
    }
    return result;
}

}  // namespace

/**
 * @brief Compare type, size, optional timestamp signature and bytes.
 * @param first First file path.
 * @param second Second file path.
 * @param shallow Whether matching modification times or cached results suffice.
 * @return Result or the first native error.
 */
Match Cmp(Path::PathView first, Path::PathView second, bool shallow) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  leftStorage, rightStorage;
        const auto& left  = Path::Detail::BorrowNative(first, leftStorage);
        const auto& right = Path::Detail::BorrowNative(second, rightStorage);
        const auto  a     = Path::Stat(left);
        const auto  b     = Path::Stat(right);
        if (!a || !b) {
            return Match::Failure(a ? b.GetError() : a.GetError());
        }
        const auto& x = a.GetValue();
        const auto& y = b.GetValue();
        if (x.type_ != std::filesystem::file_type::regular || x.type_ != y.type_ ||
            x.size_ != y.size_) {
            return Match::Success(false);
        }
        if (shallow && x.modification_time_ == y.modification_time_) {
            return Match::Success(true);
        }
        auto input = File::Open(left);
        auto other = File::Open(right);
        if (!input || !other) {
            return Match::Failure(input ? other.GetError() : input.GetError());
        }
        return CompareOpenFiles(input.GetValue(), other.GetValue(), shallow);
    } catch (const std::filesystem::filesystem_error& error) {
        return Match::Failure(error.code());
    }
}

/**
 * @brief Collect the result category for each requested name.
 * @param left Left directory root.
 * @param right Right directory root.
 * @param names Input names in comparison order.
 * @param shallow Whether matching stat signatures are sufficient.
 * @return Groups or a root path validation error.
 */
Path::PathResult<FileGroups> CmpFiles(
    Path::PathView                  left,
    Path::PathView                  right,
    std::span<const Path::PathView> names,
    bool                            shallow) {
    using Return = Path::PathResult<FileGroups>;
    try {
        NativePath  leftStorage, rightStorage;
        const auto& first  = Path::Detail::BorrowNative(left, leftStorage);
        const auto& second = Path::Detail::BorrowNative(right, rightStorage);
        if (!IsValidFilePath(first) || !IsValidFilePath(second)) {
            return Return::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        FileGroups grouped;
        for (const auto name : names) {
            NativePath  scratch;
            const auto& entry = Path::Detail::BorrowNative(name, scratch);
            const auto  match = Cmp(first / entry, second / entry, shallow);
            auto&       group =
                match ? (match.GetValue() ? grouped.match_ : grouped.mismatch_) : grouped.errors_;
            group.push_back(entry);
        }
        return Return::Success(std::move(grouped));
    } catch (const std::filesystem::filesystem_error& error) {
        return Return::Failure(error.code());
    }
}

/**
 * @brief Clear all sampled comparison results.
 */
void ClearCache() {
    auto&                 cache = Comparisons();
    const std::lock_guard lock(cache.mutex_);
    cache.entries_.clear();
}

}  // namespace XOS::Common::FileCmp
