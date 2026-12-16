/**
 * @file read-cache.h
 * @brief A bounded decoded page LRU indexed by contiguous slots.
 */

#ifndef STRATA_FS_READ_CACHE_H
#define STRATA_FS_READ_CACHE_H

#include "database/record.h"
#include "edit-record.h"
#include "slice-record.h"

#include <algorithm>
#include <bit>
#include <functional>

namespace XOS::Strata::Detail {

/**
 * @brief Intrusive indices avoid a list node and a hash node per verified page.
 */
struct PageSlot {
    /**
     * @brief Exact immutable file key, logical page, and hash and recency links.
     */
    std::string path_;
    Number      version_ = 0, page_ = 0;
    int         chain_ = -1, newer_ = -1, older_ = -1;

    /**
     * @brief Owned verified bytes, with implicit trailing zeros.
     */
    Bytes bytes_;
};

/**
 * @brief Shared page LRU with a separate single-revision range accelerator, under the volume lock.
 */
class ReadCache {
public:

    /**
     * @brief Live image name and revision. Protected and historical files bypass this cache.
     */
    std::string path_;
    Number      version_ = 0;

    /**
     * @brief Checkpoints and optional read-ahead window for this exact file revision.
     */
    SliceIndex slices_;

    /**
     * @brief Detect consecutive misses without allocating a window on the first access.
     * @param fd Descriptor used for this request.
     * @param version File revision, checked again when looking up the actual window.
     * @param page Logical page of the miss.
     * @param full True only for a complete, aligned page.
     * @return Whether this miss continues a possible scan. This never authorizes a cache hit.
     */
    [[nodiscard]] bool Advance(int fd, Number version, Number page, bool full) noexcept {
        const bool next = full && fd == scan_fd_ && version == scan_version_ && page == scan_next_;
        scan_fd_        = fd;
        scan_version_   = version;
        scan_next_      = full ? page + 1 : -1;
        return next;
    }

    /**
     * @brief Count logical pages currently charged across all revisions and ranges.
     * @return Resident slot count including the range accelerator.
     */
    std::size_t Occupied() const noexcept {
        return slots_.size() + reserved_;
    }

    /**
     * @brief Release decoded bytes while retaining reusable index capacities.
     */
    void Clear() noexcept {
        ClearPages();
        ClearRange();
    }

    /**
     * @brief Drop the revision-specific index without evicting verified pages of other files.
     */
    void ClearRange() noexcept {
        path_.clear();
        version_ = 0;
        if (reserved_) {
            slices_.Clear();
            Bytes{}.swap(input_);
            std::vector<EditRecord>{}.swap(records_);
            reserved_ = 0;
            ranges_.clear();
            range_start_ = -1;
        }
    }

    /**
     * @brief Release pages when a complete file image consumes part of the shared budget.
     * @param limit Available logical pages.
     */
    void Trim(std::size_t limit) noexcept {
        if (reserved_ > limit) {
            ClearRange();
        }
        TrimSlots(limit - reserved_);
    }

    /**
     * @brief Retain the existing dense region during a write to its exact revision.
     * @param prior Temporary owner, discarded on a failed commit.
     */
    void DetachRange(ReadCache& prior) noexcept {
        prior.range_start_ = range_start_;
        prior.ranges_.swap(ranges_);
        range_start_ = -1;
    }

    /**
     * @brief Retain whole slabs within the remaining budget and update their bytes in edit order.
     * @param prior Range saved from the same file before publication.
     * @param budget Total cache bytes after complete images.
     * @param span Logical page size.
     */
    void MergeRange(ReadCache& prior, Number budget, Number span) {
        if (records_.empty() || prior.ranges_.empty() || budget < span) {
            return;
        }
        const auto  width = SlabSize(span);
        const auto  limit = static_cast<std::size_t>(budget / span);
        std::size_t count = 0;
        for (const auto& slab : prior.ranges_) {
            const auto cost = (slab.capacity() + span - 1) / span;
            if (slots_.size() + reserved_ + cost > limit) {
                break;
            }
            ++count;
            reserved_ += cost;
        }
        if (!count) {
            return;
        }
        prior.ranges_.resize(count);
        prior.DetachRange(*this);
        for (const auto& item : records_) {
            auto pos = item.page_ * span + item.start_ - range_start_;
            if (pos < 0) {
                continue;
            }
            const auto slot = static_cast<std::size_t>(pos) / width;
            if (slot >= ranges_.size()) {
                break;
            }
            const auto offset = static_cast<std::size_t>(pos) % width;
            auto&      bytes  = ranges_[slot];
            if (offset < bytes.size()) {
                const auto copied = std::min<std::size_t>(bytes.size() - offset, item.count_);
                std::memcpy(bytes.data() + offset, input_.data() + item.source_, copied);
            }
        }
    }

    /**
     * @brief Keep the last committed run within the same budget as decoded pages.
     * @param prior Dense data belonging to the original revision of this same file.
     * @param path Ordinary absolute path, never an encrypted or detached object.
     * @param version Published file revision.
     * @param edits Complete run sorted by page then source offset. May be consumed.
     * @param input Immutable patch bytes from the successful transaction. May be consumed.
     * @param budget Available content cache bytes after full images.
     * @param span Logical page size in bytes.
     */
    void Remember(
        ReadCache&               prior,
        const std::string&       path,
        Number                   version,
        std::vector<EditRecord>& edits,
        Bytes&                   input,
        Number                   budget,
        Number                   span) {
        /*
         * Transfer a contiguous run without per-page allocations. Recheck both
         * the sorted destinations and the original source order. Adjacent
         * fragments alone do not establish an unmodified linear mapping.
         */
        if (edits.empty() || budget < span) {
            return;
        }
        /*
         * A short disjoint append at the end of a long stream must not evict
         * the entire preceding range. Edits are already sorted by page. Use
         * the start of the first page as a conservative non-overlap check.
         */
        const auto width = SlabSize(span);
        if (prior.ranges_.size() > 1 && input.size() <= width) {
            const auto end = prior.range_start_ +
                             static_cast<Number>(
                                 (prior.ranges_.size() - 1) * width + prior.ranges_.back().size());
            if (edits.front().page_ * span >= end) {
                std::size_t cost = 0;
                for (const auto& slab : prior.ranges_) {
                    cost += (slab.capacity() + span - 1) / span;
                }
                if (cost <= static_cast<std::size_t>(budget / span)) {
                    Clear();
                    prior.DetachRange(*this);
                    reserved_ = cost;
                    path_     = path;
                    version_  = version;
                    return;
                }
            }
        }
        const auto pages = (input.capacity() + span - 1) / span;
        if (pages <= static_cast<std::size_t>(budget / span) &&
            input.capacity() / 2 <= input.size() &&
            input.size() >= static_cast<std::size_t>(span)) {
            const auto  first    = edits.front().page_ * span + edits.front().start_;
            std::size_t consumed = 0;
            for (const auto& item : edits) {
                if (item.source_ != consumed ||
                    item.page_ * span + item.start_ != first + static_cast<Number>(consumed)) {
                    break;
                }
                consumed += item.count_;
            }
            if (consumed == input.size() && first % span == 0) {
                Clear();
                if (input.size() <= width) {
                    ranges_.emplace_back().swap(input);
                    reserved_ = pages;
                } else {
                    /*
                     * Slabs can be surrendered independently on the next sparse
                     * write, avoiding a second copy of all surviving bytes.
                     */
                    for (std::size_t pos = 0; pos < input.size(); pos += width) {
                        const auto* start = input.data() + pos;
                        auto&       slab  = ranges_.emplace_back(
                            start, start + std::min(width, input.size() - pos));
                        reserved_ += (slab.capacity() + span - 1) / span;
                    }
                    if (reserved_ > static_cast<std::size_t>(budget / span)) {
                        Clear();
                        return;
                    }
                }
                range_start_ = first;
                path_        = path;
                version_     = version;
                return;
            }
        }

        /*
         * Sparse fragments share the budget with complete decoded pages.
         */
        const auto limit = static_cast<std::size_t>(std::max<Number>(0, budget / 2));
        if (input.size() + edits.size() * sizeof(EditRecord) > limit ||
            input.size() / edits.size() >= static_cast<std::size_t>(span / 2)) {
            return;
        }
        ClearRange();
        if (input.capacity() + edits.capacity() * sizeof(EditRecord) <= limit) {
            input_.swap(input);
            records_.swap(edits);
        } else {
            /*
             * A prior large write may have left oversized scratch arrays. Retain
             * just the valid bytes, without charging their unused capacity twice.
             */
            input_   = input;
            records_ = edits;
        }
        const auto bytes = input_.capacity() + records_.capacity() * sizeof(EditRecord);
        reserved_        = (bytes + span - 1) / span;
        if (bytes > limit || reserved_ * span > static_cast<std::size_t>(budget)) {
            ClearRange();
            return;
        }
        TrimSlots(static_cast<std::size_t>(budget / span) - reserved_);
        path_    = path;
        version_ = version;
    }

    /**
     * @brief Read only a range completely supplied by its newest overlapping edit.
     * @param page Logical page for a matching path and revision.
     * @param span Logical page size in bytes.
     * @param start First requested byte inside the page.
     * @param count Nonempty range ending within this page.
     * @param output Writable destination, unchanged on a miss.
     * @return False for mixed sources, uncertain coverage or a cold range.
     */
    [[nodiscard]] bool ReadPatch(
        Number         page,
        Number         span,
        std::size_t    start,
        std::size_t    count,
        unsigned char* output) const noexcept {
        if (range_start_ >= 0) {
            const auto pos   = page * span + static_cast<Number>(start) - range_start_;
            const auto width = SlabSize(span);
            if (pos >= 0 && static_cast<std::size_t>(pos) / width < ranges_.size()) {
                const auto& data   = ranges_[static_cast<std::size_t>(pos) / width];
                const auto  offset = static_cast<std::size_t>(pos) % width;
                if (offset + count <= data.size()) {
                    std::memcpy(output, data.data() + offset, count);
                    return true;
                }
            }
        }
        if (records_.empty() || count == static_cast<std::size_t>(span)) {
            return false;
        }
        /*
         * Later fragments win. Never reuse an older full match across a newer
         * partial overlap. Bound the reverse walk for repeatedly edited pages.
         */
        auto end = std::upper_bound(
            records_.begin(), records_.end(), page, [](Number number, const EditRecord& item) {
                return number < item.page_;
            });
        for (unsigned i = 0; i < 16 && end != records_.begin(); ++i) {
            const auto& item = *--end;
            if (item.page_ != page) {
                break;
            }
            const auto limit = item.start_ + item.count_;
            if (start >= limit || start + count <= item.start_) {
                continue;
            }
            if (start < item.start_ || start + count > limit) {
                return false;
            }
            std::memcpy(output, input_.data() + item.source_ + (start - item.start_), count);
            return true;
        }
        return false;
    }

    /**
     * @brief Promote the exact file revision and page in constant expected time.
     * @param path Canonical live file path.
     * @param version Exact revision owning the page.
     * @param page Nonnegative page index.
     * @return Borrowed prefix until the next cache mutation or null on a miss.
     */
    const Bytes* Find(const std::string& path, Number version, Number page) noexcept {
        if (buckets_.empty()) {
            return nullptr;
        }

        /*
         * Resolve collisions only within the selected bucket.
         */
        for (int i = Bucket(path, version, page); i >= 0; i = slots_[i].chain_) {
            const auto& candidate = slots_[i];
            if (candidate.page_ == page && candidate.version_ == version &&
                candidate.path_ == path) {
                if (i != newest_) {
                    Unlink(i);
                    Promote(i);
                }
                return &slots_[i].bytes_;
            }
        }
        return nullptr;
    }

    /**
     * @brief Update a verified base page in place while the committing writer owns the lock.
     * @param path Ordinary file path.
     * @param previous Original revision of the page.
     * @param version Private target revision. Abort invalidates all speculative entries.
     * @param items Final edits of one page in write order.
     * @param input Immutable source bytes for this write group.
     * @return Complete page prefix or null when its base is absent.
     */
    const Bytes* Refresh(
        const std::string&          path,
        Number                      previous,
        Number                      version,
        std::span<const EditRecord> items,
        const Bytes&                input) {
        const auto page = items.front().page_;
        if (!Find(path, previous, page)) {
            return nullptr;
        }
        auto& slot = slots_[newest_];
        Detach(newest_);
        auto& head    = Bucket(path, version, page);
        slot.version_ = version;
        slot.chain_   = head;
        head          = newest_;
        for (const auto& item : items) {
            const auto end = item.start_ + item.count_;
            if (slot.bytes_.size() < end) {
                slot.bytes_.resize(end);
            }
            std::memcpy(slot.bytes_.data() + item.start_, input.data() + item.source_, item.count_);
        }
        return &slot.bytes_;
    }

    /**
     * @brief Obtain a direct-mapped hash record for a large file without exceeding the page budget.
     * @param path Ordinary absolute file path.
     * @param version Exact revision.
     * @param page Logical page index.
     * @param span Page size supporting slice verification.
     * @param limit Content budget in pages after complete file images.
     * @param streaming Allow an aligned stream to reclaim slots after scattered reads.
     * @return Borrowed candidate. A different page number indicates a collision or a cold record.
     */
    SliceRecord* Slices(
        const std::string& path,
        Number             version,
        Number             page,
        Number             span,
        std::size_t        limit,
        bool               streaming) {
        Trim(limit);
        if (path_ != path || version_ != version) {
            ClearRange();
            path_    = path;
            version_ = version;
        }
        if (auto* slot = slices_.Slot(page)) {
            return slot;
        }

        /*
         * Reserve about 1/128 of the shared cache up to 1 MiB. Surrender
         * a dense suffix if necessary, then make room for verified read-ahead.
         */
        const auto minimum =
            limit >= 64 || (streaming && limit >= kPageGroup + 1) ? kPageGroup + 1 : 1;
        const auto pages   = std::clamp<std::size_t>(limit / 128, minimum, (1 << 20) / span);
        const auto needed  = reserved_ + slots_.size() + pages;
        const auto release = needed > limit && ranges_.size() > 1
                                 ? (ranges_.back().capacity() + span - 1) / span
                                 : 0;
        if (needed - release > limit) {
            /*
             * Random misses may have filled every slot. Retire at most one
             * window from the end of the slot array. Unlink before popping
             * so hash chains and LRU links never point beyond the new end.
             */
            const auto excess = needed - release - limit;
            if (!streaming || excess > slots_.size()) {
                return nullptr;
            }
            TrimSlots(slots_.size() - excess);
        }
        if (!slices_.Reserve(pages * span, span)) {
            return nullptr;
        }
        if (release) {
            ranges_.pop_back();
            reserved_ -= release;
        }
        reserved_ += pages;
        return slices_.Slot(page);
    }

    /**
     * @brief Admit one missing, verified prefix and recycle the least recent slot.
     * @param path Current canonical path.
     * @param version Current revision number.
     * @param page Page index absent from this cache.
     * @param bytes Ownership transferred from the read scratch buffer.
     * @param limit Positive page budget after complete images.
     */
    void
    Insert(const std::string& path, Number version, Number page, Bytes&& bytes, std::size_t limit) {
        if (!limit) {
            return;
        }
        /*
         * A descriptor switch must not evict the preceding file's verified
         * base pages. Long paths bypass admission to bound per-slot key storage.
         */
        if (path.size() > 256) {
            return;
        }
        Trim(limit);
        if (limit <= reserved_) {
            return;
        }
        limit -= reserved_;

        /*
         * Cap index growth even for a sparse file with an excessive declared budget.
         */
        if (buckets_.empty() || (slots_.size() == buckets_.size() / 2 && slots_.size() < limit &&
                                 slots_.size() < 65536)) {
            /*
             * A shared workspace may have received more space since its first
             * miss. Round directory capacity up so each additional page of
             * credit does not rehash the entire index. Admission still uses limit.
             */
            const auto capacity = std::bit_ceil(std::min<std::size_t>(limit, 65536));
            buckets_.assign(capacity * 2 + 1, -1);
            slots_.reserve(capacity);
            for (std::size_t i = 0; i < slots_.size(); ++i) {
                auto& entry  = slots_[i];
                auto& head   = Bucket(entry.path_, entry.version_, entry.page_);
                entry.chain_ = head;
                head         = static_cast<int>(i);
            }
        }
        int index = static_cast<int>(slots_.size());
        if (slots_.size() >= std::min(limit, buckets_.size() / 2)) {
            index = oldest_;
            Detach(index);
            Unlink(index);
        } else {
            slots_.emplace_back();
        }

        auto& slot    = slots_[index];
        auto& head    = Bucket(path, version, page);
        slot.path_    = path;
        slot.version_ = version;
        slot.page_    = page;
        slot.chain_   = head;
        head          = index;
        slot.bytes_.swap(bytes);
        Promote(index);
    }

private:

    /**
     * @brief Distribute files published in the same transaction across independent buckets.
     * @param path Canonical absolute path, also compared exactly after a hash match.
     * @param version Immutable revision tag.
     * @param page Logical page number.
     * @return Mutable slot index for this bucket.
     */
    int& Bucket(const std::string& path, Number version, Number page) noexcept {
        const auto key = static_cast<std::uint64_t>(version) * 0x9e3779b185ebca87ULL +
                         static_cast<std::uint64_t>(page);
        return buckets_[(key ^ std::hash<std::string>{}(path)) % buckets_.size()];
    }

    /**
     * @brief Release only the suffix displaced by a growing range or file image.
     * @param limit Number of whole decoded pages still covered by the grant.
     */
    void TrimSlots(std::size_t limit) noexcept {
        /*
         * Slot numbers in both hash and LRU chains stay stable for every
         * surviving entry. Release all buckets when the grant is revoked.
         */
        if (!limit && !slots_.empty()) {
            ClearPages();
            return;
        }
        while (slots_.size() > limit) {
            const auto index = static_cast<int>(slots_.size() - 1);
            Detach(index);
            Unlink(index);
            slots_.pop_back();
        }
    }

    /**
     * @brief Release only decoded page slots and their lookup table.
     */
    void ClearPages() noexcept {
        newest_ = oldest_ = -1;
        slots_.clear();
        buckets_.clear();
    }

    /**
     * @brief Remove an existing slot from its hash bucket before changing its key.
     * @param index Slot still linked to the bucket of its original revision.
     */
    void Detach(int index) noexcept {
        auto* link = &Bucket(slots_[index].path_, slots_[index].version_, slots_[index].page_);
        while (*link != index) {
            link = &slots_[*link].chain_;
        }
        *link = slots_[index].chain_;
    }

    /**
     * @brief Remove one live slot from the recency chain.
     * @param index Currently linked slot.
     */
    void Unlink(int index) noexcept {
        auto& slot = slots_[index];
        if (slot.older_ >= 0) {
            slots_[slot.older_].newer_ = slot.newer_;
        } else {
            oldest_ = slot.newer_;
        }
        if (slot.newer_ >= 0) {
            slots_[slot.newer_].older_ = slot.older_;
        } else {
            newest_ = slot.older_;
        }
    }

    /**
     * @brief Insert a detached slot at the recent end.
     * @param index New or just unlinked slot.
     */
    void Promote(int index) noexcept {
        auto& slot  = slots_[index];
        slot.newer_ = -1;
        slot.older_ = newest_;
        if (newest_ >= 0) {
            slots_[newest_].newer_ = index;
        } else {
            oldest_ = index;
        }
        newest_ = index;
    }

    /**
     * @brief Last miss descriptor, revision and expected next page. Negative disables prediction.
     */
    int    scan_fd_      = -1;
    Number scan_version_ = 0, scan_next_ = -1;

    /**
     * @brief Immutable edit records, source bytes and total reserved pages.
     */
    std::vector<EditRecord> records_;
    Bytes                   input_;
    std::size_t             reserved_ = 0;

    /**
     * @brief Choose an integral number of pages so one fragment never crosses slabs.
     * @param span Logical page size.
     * @return Positive slab size in bytes.
     */
    static std::size_t SlabSize(Number span) noexcept {
        return std::max<Number>(1, (1 << 20) / span) * span;
    }

    /**
     * @brief Page-aligned start and independent backing slabs of a committed dense range.
     */
    Number             range_start_ = -1;
    std::vector<Bytes> ranges_;

    /**
     * @brief Stable indices refer to contiguous page descriptors, never heap list nodes.
     */
    std::vector<PageSlot> slots_;
    std::vector<int>      buckets_;
    int                   newest_ = -1, oldest_ = -1;
};

}

#endif
