/**
 * @file file-edit.cc
 * @brief Coalesce edits within a single copy-on-write revision.
 */

#include "file-edit.h"

#include "arena.h"
#include "links.h"
#include "pages.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace XOS::Strata {

using namespace Detail;

namespace {

/**
 * @brief Keep the newest aligned write per cell without modifying the retry buffer.
 * @param items Fragments of a single page in arrival order.
 * @param cell Width of one bit in the coverage mask.
 * @param winners Storage for the latest disjoint writes.
 * @return Compacted range or the original range when a partial cell needs ordered replay.
 */
std::span<const EditRecord> LatestCells(
    std::span<const EditRecord> items,
    std::size_t                 cell,
    std::array<EditRecord, 64>& winners) {
    std::uint64_t cells = 0;
    auto          next  = winners.size();
    for (auto i = items.size(); i > 0; --i) {
        const auto& item = items[i - 1];
        if (item.count_ != cell || item.start_ % cell) {
            return items;
        }
        const auto bit = std::uint64_t{1} << (item.start_ / cell);
        if (!(cells & bit)) {
            winners[--next] = item;
            cells |= bit;
        }
    }
    return std::span<const EditRecord>(winners).subspan(next);
}

/**
 * @brief Preserve delta capacity across pressure spills by joining adjacent disjoint cells.
 * @param engine Locked writer with a bounded spill or a pending publication.
 * @param path Current file in the writeback group.
 * @param page Logical page receiving the edits.
 * @param cells Latest nonoverlapping 4 KiB winners, local to the current flush.
 * @param data Stable source buffer of the writeback group.
 * @return Number of cells staged, so a fallback only applies the remaining edits.
 */
std::size_t StoreCells(
    Engine&               engine,
    const std::string&    path,
    Number                page,
    std::span<EditRecord> cells,
    const unsigned char*  data) {
    constexpr std::size_t kWidth = SliceRecord::width_;
    std::ranges::sort(cells, {}, &EditRecord::start_);
    const auto paired = [&](std::size_t i) {
        return i + 1 < cells.size() && cells[i].start_ + kWidth == cells[i + 1].start_;
    };
    Number remaining = 0;
    for (std::size_t i = 0; i < cells.size(); i += paired(i) ? 2 : 1) {
        ++remaining;
    }

    std::array<unsigned char, kWidth * 2> joined;
    std::size_t                           i = 0;
    while (i < cells.size() && !engine.db_.error_) {
        ByteView   input(data + cells[i].source_, kWidth);
        const bool pair = paired(i);
        if (pair) {
            std::memcpy(joined.data(), input.data(), kWidth);
            std::memcpy(joined.data() + kWidth, data + cells[i + 1].source_, kWidth);
            input = joined;
        }
        if (!StoreDelta(engine, path, page, cells[i].start_, input, remaining)) {
            break;
        }
        --remaining;
        i += pair ? 2 : 1;
    }
    return i;
}

}

/**
 * @brief Borrow the locked file state until the synchronous callback exits.
 * @param engine Exclusive writer.
 * @param path Stable handle path.
 * @param info Original version with mutable logical length.
 * @param readable Allow positioned reads.
 * @param image Optional extracted cache entry.
 * @param run Per-file edits borrowed under the volume lock.
 */
FileEdit::FileEdit(
    Detail::Engine&             engine,
    const std::string&          path,
    Version&                    info,
    bool                        readable,
    std::vector<unsigned char>* image,
    Detail::WriteRun&           run)
    : engine_(engine), path_(path), info_(info), run_(run), readable_(readable), image_(image) {
    if (run_.fd_ < 0) {
        run_.ClearDirty();
    }
}

/**
 * @brief Record the first failure even if the caller ignores the return value.
 * @param error Positive errno code.
 * @return Always minus one.
 */
int FileEdit::Fail(int error) const noexcept {
    engine_.db_.Fail(error);
    errno = engine_.db_.error_;
    return -1;
}

/**
 * @brief Merge a bounded run in logical page order while preserving overlapping writes.
 */
void FileEdit::FlushRun() const {
    /*
     * The source position increases for every write, so even an unstable sort
     * produces the original application order inside a page.
     */
    if (!run_.HasEdits()) {
        return;
    }
    auto& run     = run_;
    auto& state   = run.Scratch();
    auto& records = state.edits_;
    if (run.fd_ < 0 || state.sorted_ != records.size()) {
        if (!std::is_sorted(records.begin(), records.end())) {
            std::sort(records.begin(), records.end());
        }
        if (run.fd_ >= 0) {
            state.sorted_ = records.size();
        }
    }

    /*
     * Skip any prefix shadowed by a full replacement. Load at most one base page
     * and write one immutable result for each page in the run.
     */
    const auto  span  = engine_.options_.page_size_;
    const auto* data  = state.inputs_.data();
    auto&       bytes = engine_.page_;
    for (std::size_t i = 0; i < records.size() && !engine_.db_.error_;) {
        auto page  = records[i].page_;
        auto first = i;
        while (i < records.size() && records[i].page_ == page) {
            if (records[i].count_ == span) {
                first = i;
            }
            ++i;
        }
        auto        items = std::span<const EditRecord>(records).subspan(first, i - first);
        const auto& head  = items.front();
        if (items.size() == 1 && head.count_ == span) {
            /*
             * A group cannot straddle a later edit to its final page. Require
             * both logical and source adjacency after sorting sparse records.
             */
            if (records.size() - first >= kPageGroup && info_.key_.empty()) {
                const auto next = first + kPageGroup;
                bool       full = next == records.size() ||
                                  records[next].page_ != page + static_cast<Number>(kPageGroup) - 1;
                for (std::size_t j = 1; j < kPageGroup && full; ++j) {
                    const auto& item = records[first + j];
                    full = item.page_ == page + static_cast<Number>(j) && item.count_ == span &&
                           item.source_ == head.source_ + j * span;
                }
                if (full && StoreGroup(
                                engine_,
                                path_,
                                page,
                                ByteView(data + head.source_, kPageGroup * span),
                                run_.fd_ >= 0)) {
                    i = next;
                    continue;
                }
            }
            Store(engine_, path_, page, ByteView(data + head.source_, head.count_), info_.key_);
            continue;
        }

        /*
         * A scattered run covering every cell is a complete replacement. Never
         * read its base. Keep overlapping and unaligned writes in source order.
         */
        std::array<EditRecord, 64> winners;
        bool                       covered = head.count_ == span;
        const auto                 cell    = DirtyPage::CellSize(span);
        if (items.size() > 1 && head.count_ == cell && !covered) {
            items = LatestCells(items, cell, winners);
            covered =
                items.data() != &head && items.size() * cell == static_cast<std::size_t>(span);
#ifndef STRATA_NO_PERF
            if (current_profile) {
                current_profile->shadowed_ += i - first - items.size();
                current_profile->covered_ += covered;
            }
#endif
        }

        /*
         * A mixed workload often verifies the base immediately before
         * publication. Reuse that page for the merge and for the next read.
         * Explicit edits may have already changed their base in this transaction.
         */
        const Bytes* merged = nullptr;
#ifndef STRATA_NO_CACHE
        if (!covered && run.fd_ >= 0 && info_.key_.empty()) {
            merged = engine_.read_cache_.Refresh(
                path_, run.version_, engine_.seq_, items, state.inputs_);
        }
#endif
        /*
         * Beyond four fragments only use the extra depth for independent,
         * aligned winners covering at most half the page. Partial overlaps
         * keep the ordered replay path.
         */
        const bool scattered = items.data() != &head && items.size() <= kDeltaLimit &&
                               items.size() * cell <= static_cast<std::size_t>(span / 2);
        if (scattered && cell == SliceRecord::width_ &&
            cell * 2 <= static_cast<std::size_t>(span / 8) &&
            (engine_.spilling_ || engine_.db_.PendingWal())) {
            const auto stored =
                StoreCells(engine_, path_, page, std::span(winners).last(items.size()), data);
            items = items.subspan(stored);
            if (items.empty() || engine_.db_.error_) {
                continue;
            }
        } else if ((items.size() <= 4 || scattered) && items.front().count_ <= span / 8) {
            /*
             * Short runs avoid a random base read. If the delta chain is full,
             * materialize it once and replay just the uncommitted suffix.
             */
            while (!items.empty() && !engine_.db_.error_) {
                const auto& item = items.front();
                if (!StoreDelta(
                        engine_,
                        path_,
                        page,
                        item.start_,
                        ByteView(data + item.source_, item.count_),
                        static_cast<Number>(items.size()))) {
                    break;
                }
                items = items.subspan(1);
            }
            if (items.empty() || engine_.db_.error_) {
                continue;
            }
        }
        if (merged) {
            Store(engine_, path_, page, *merged, info_.key_);
            continue;
        }
        if (covered) {
            bytes.resize(span);
        } else {
            bytes = Load(engine_, path_, engine_.seq_, page, info_.key_);
            if (engine_.db_.error_) {
                break;
            }
        }
        for (const auto& entry : items) {
            auto end = entry.start_ + entry.count_;
            if (bytes.size() < end) {
                bytes.resize(end);
            }
            std::memcpy(bytes.data() + entry.start_, data + entry.source_, entry.count_);
        }
        Store(engine_, path_, page, bytes, info_.key_);
    }
    if (run_.fd_ < 0) {
        run_.ClearEdits();
    }
}

/**
 * @brief Materialize dirty pages in the current transaction without publishing a new head.
 */
void FileEdit::Flush() {
    FlushRun();

    /*
     * Finish a single pending sparse page before reusing its storage.
     */
    if (pending_ >= 0) {
        Store(engine_, path_, pending_, engine_.page_, info_.key_);
        pending_ = -1;
    }
    if (!image_) {
        return;
    }

    /*
     * The dense dirty map is bounded by the file image budget, never by sparse file size.
     */
    const auto span     = static_cast<std::size_t>(engine_.options_.page_size_);
    const auto coverage = run_.Dirty();
    for (std::size_t i = 0; i < coverage.size() && !engine_.db_.error_; ++i) {
        auto [start, end, cells] = coverage[i];
        if (!end) {
            continue;
        }

        /*
         * Each physical page belongs to exactly one allocation. Never construct a
         * borrowed group that crosses the boundary between the two vectors.
         */
        const auto  absolute = i * span;
        const bool  suffix   = absolute >= image_->size();
        const auto& source   = suffix ? run_.Scratch().inputs_ : *image_;
        const auto  base     = suffix ? absolute - image_->size() : absolute;
        if (suffix && !base && !engine_.borrowed_.empty()) {
            FlushContent(engine_);
        }
        auto page = ByteView(source).subspan(base, std::min(span, source.size() - base));

        /*
         * Only group fully dirty pages. A sparse pair touching opposite ends
         * must retain the small-delta path even when its outer bounds span a page.
         */
        if (!start && end == span && info_.key_.empty() && coverage.size() - i >= kPageGroup &&
            source.size() - base >= kPageGroup * span) {
            const auto width = (span + DirtyPage::CellSize(span) - 1) / DirtyPage::CellSize(span);
            const auto mask  = UINT64_MAX >> (64 - width);
            bool       dense = true;
            for (std::size_t j = 0; j < kPageGroup && dense; ++j) {
                const auto& dirty = coverage[i + j];
                dense             = !dirty.start_ && dirty.end_ == span && dirty.cells_ == mask;
            }
            if (dense && StoreGroup(
                             engine_,
                             path_,
                             i,
                             ByteView(source).subspan(base, kPageGroup * span),
                             run_.fd_ >= 0)) {
                i += kPageGroup - 1;
                continue;
            }
        }

        /*
         * Avoid promoting two distant 4 KiB writes to a 64 KiB full-page copy.
         * Limit scattered writes to eight cells. Dense edits and deep delta chains
         * fall back to the verified complete image.
         */
        const auto cell       = DirtyPage::CellSize(span);
        const auto dirtyCount = std::popcount(cells);
        if (end - start > span / 8 && cell <= span / 8 && dirtyCount <= kDeltaLimit &&
            static_cast<std::size_t>(dirtyCount) * cell <= span / 2) {
            while (cells && !engine_.db_.error_) {
                auto offset = static_cast<std::size_t>(std::countr_zero(cells)) * cell;
                auto first  = std::max<std::size_t>(start, offset);
                auto limit  = std::min<std::size_t>(end, offset + cell);

                /*
                 * Adjacent dirty cells can share one immutable delta and one
                 * reference update as long as the delta length stays bounded.
                 */
                auto rest = cells & (cells - 1);
                while (rest && static_cast<std::size_t>(std::countr_zero(rest)) * cell == limit &&
                       std::min<std::size_t>(end, limit + cell) - first <= span / 8) {
                    limit = std::min<std::size_t>(end, limit + cell);
                    rest &= rest - 1;
                }
                if (!StoreDelta(
                        engine_,
                        path_,
                        i,
                        first,
                        page.subspan(first, limit - first),
                        1 + std::popcount(rest))) {
                    break;
                }
                cells = rest;
            }
            if (cells && !engine_.db_.error_) {
                Store(engine_, path_, i, page, info_.key_);
            }
        } else if (!StoreDelta(engine_, path_, i, start, page.subspan(start, end - start))) {
            Store(engine_, path_, i, page, info_.key_);
        }
    }
    if (run_.fd_ < 0) {
        run_.ClearDirty();
    }
}

/**
 * @brief Overwrite a range in the pending revision. Later writes take precedence.
 * @param buffer Source borrowed for this call, nullable for zero length.
 * @param count Number of source bytes.
 * @param offset Nonnegative byte position, independent of the descriptor cursor.
 * @return Bytes staged or minus one with errno. Durability follows the volume mode.
 */
std::int64_t FileEdit::Pwrite(const void* buffer, std::size_t count, std::int64_t offset) {
    /*
     * Validate the addition before growing a cached image or sharing any segment links.
     */
    const auto& options = engine_.options_;
    if (engine_.db_.error_) {
        return Fail(engine_.db_.error_);
    }
    if (offset < 0 || count > static_cast<std::uint64_t>(kMax - offset)) {
        return Fail(EINVAL);
    }
    if (!count) {
        return 0;
    }
    if (!buffer) {
        return Fail(EFAULT);
    }
    auto end = offset + static_cast<Number>(count);
    if (end > options.max_file_size_) {
        return Fail(EFBIG);
    }

    /*
     * Share only once. A zero source revision tells Publish that the links already exist.
     */
    if (info_.version_) {
        if (info_.size_) {
            ShareBlocks(
                engine_, path_, path_, info_.version_, (info_.size_ - 1) / options.block_size_);
            if (engine_.db_.error_) {
                return Fail(engine_.db_.error_);
            }
        }
        info_.version_ = 0;
        info_.source_  = 0;
    }
    const auto span = options.page_size_;
    if (image_ && end > engine_.CacheLimit(end) && !run_.Split()) {
        Flush();
        image_ = nullptr;
        if (engine_.db_.error_) {
            return Fail(engine_.db_.error_);
        }
    }

    /*
     * Overlaps update the same owned bytes. Page hashing and mapping wait until publication.
     */
    if (image_) {
        /*
         * Append directly into uninitialized vector capacity. Only sparse gaps need zero fill.
         */
        if (run_.Split()) {
            run_.CopyIn(static_cast<const unsigned char*>(buffer), count, offset);
        } else if (offset == info_.size_) {
            const auto* first = static_cast<const unsigned char*>(buffer);
            image_->insert(image_->end(), first, first + count);
        } else {
            if (end > info_.size_) {
                image_->resize(end);
            }
            std::memcpy(image_->data() + offset, buffer, count);
        }
        auto       last     = static_cast<std::size_t>((end - 1) / span + 1);
        const auto coverage = run_.Dirty(last);

        /*
         * Record coverage from the final cached image. Later overlapping writes win.
         */
        const auto cell = DirtyPage::CellSize(span);
        for (auto pos = offset; pos < end;) {
            auto& [first, limit, cells] = coverage[pos / span];
            auto start                  = static_cast<std::uint32_t>(pos % span);
            auto length = static_cast<std::uint32_t>(std::min(end - pos, span - start));
            first       = limit ? std::min(first, start) : start;
            limit       = std::max(limit, start + length);
            cells |=
                (UINT64_MAX << (start / cell)) & (UINT64_MAX >> (63 - (start + length - 1) / cell));
            pos += length;
        }
    } else if (
        info_.key_.empty() &&
        options.edit_bytes_ >= span + static_cast<Number>(sizeof(EditRecord))) {
        /*
         * Capture only changed bytes for cold and sparse files. Spill before either
         * descriptors or data exceed the logical budget, even on one-byte writes.
         */
        auto& state   = run_.Scratch();
        auto& inputs  = state.inputs_;
        auto& records = state.edits_;
        auto  limit   = static_cast<std::size_t>(options.edit_bytes_);
        auto  source  = static_cast<const unsigned char*>(buffer);
        for (auto pos = offset; pos < end;) {
            auto start  = static_cast<std::uint32_t>(pos % span);
            auto length = static_cast<std::uint32_t>(std::min(span - start, end - pos));
            if (inputs.size() + length + (records.size() + 1) * sizeof(EditRecord) > limit) {
                FlushRun();
                if (engine_.db_.error_) {
                    return Fail(engine_.db_.error_);
                }
            }
            records.push_back(
                {pos / span, start, static_cast<std::uint32_t>(inputs.size()), length});
            inputs.insert(inputs.end(), source, source + length);
            source += length;
            pos += length;
        }
    } else {
        /*
         * Protected writes and small budgets use one page of workspace. A full replacement
         * does not fetch the old payload. Revisits resolve through the private revision.
         */
        auto&       bytes  = engine_.page_;
        const auto* source = static_cast<const unsigned char*>(buffer);
        for (auto pos = offset; pos < end;) {
            auto page   = pos / span;
            auto start  = pos % span;
            auto length = std::min(span - start, end - pos);
            if (pending_ != page) {
                Flush();
                if (engine_.db_.error_) {
                    return Fail(engine_.db_.error_);
                }
                if (page * span >= info_.size_ ||
                    (!start && length >= std::min(span, info_.size_ - pos))) {
                    bytes.clear();
                } else {
                    bytes = Load(engine_, path_, engine_.seq_, page, info_.key_);
                    if (engine_.db_.error_) {
                        return Fail(engine_.db_.error_);
                    }
                }
                pending_ = page;
            }
            auto used = static_cast<std::size_t>(start + length);
            if (bytes.size() < used) {
                bytes.resize(used);
            }
            std::memcpy(bytes.data() + start, source + (pos - offset), length);
            pos += length;
        }
    }
    info_.size_ = std::max(info_.size_, end);
    return count;
}

/**
 * @brief Read the current edit including pending writes on a read-write descriptor.
 * @param buffer Destination borrowed for this call, nullable for zero length.
 * @param count Available destination bytes.
 * @param offset Nonnegative byte position.
 * @return Bytes read, zero at end of file, or minus one with errno.
 */
std::int64_t FileEdit::Pread(void* buffer, std::size_t count, std::int64_t offset) const {
    if (engine_.db_.error_) {
        return Fail(engine_.db_.error_);
    }
    if (!readable_) {
        return Fail(EBADF);
    }
    if (offset < 0) {
        return Fail(EINVAL);
    }
    if (count && !buffer) {
        return Fail(EFAULT);
    }
    if (offset >= info_.size_ || !count) {
        return 0;
    }

    /*
     * Bound all reads by the tentative EOF, including any newly created sparse gap.
     */
    const auto length = std::min<std::size_t>(info_.size_ - offset, count);
    if (image_) {
        std::memcpy(buffer, image_->data() + offset, length);
        return length;
    }

    /*
     * Keep the pending page intact when a read crosses it in either direction.
     */
    FlushRun();
    if (engine_.db_.error_) {
        return Fail(engine_.db_.error_);
    }
    const auto version = info_.version_ ? info_.version_ : engine_.seq_;
    const auto span    = engine_.options_.page_size_;
    for (std::size_t done = 0; done < length;) {
        auto        pos   = offset + static_cast<Number>(done);
        auto        page  = pos / span;
        std::size_t start = pos % span;
        auto        n     = std::min<std::size_t>(length - done, span - start);
        Bytes       decoded;
        if (page != pending_) {
            decoded = Load(engine_, path_, version, page, info_.key_);
            if (engine_.db_.error_) {
                return Fail(engine_.db_.error_);
            }
        }
        const auto& bytes  = page == pending_ ? engine_.page_ : decoded;
        auto        copied = bytes.size() > start ? std::min(n, bytes.size() - start) : 0;
        auto*       target = static_cast<unsigned char*>(buffer) + done;
        if (copied) {
            std::memcpy(target, bytes.data() + start, copied);
        }
        if (copied < n) {
            std::memset(target + copied, 0, n - copied);
        }
        done += n;
    }
    return length;
}

}
