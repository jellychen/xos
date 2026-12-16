/**
 * @file pages.h
 * @brief Fixed memory page cache and sequential bulk loader for immutable B+ trees.
 */

#ifndef STRATA_FS_METADATA_PAGES_H
#define STRATA_FS_METADATA_PAGES_H

#include "page.h"
#include "page-budget.h"

#include "../options.h"

namespace XOS::Strata::Detail {

struct Container;
struct Inspection;

namespace Metadata {

/**
 * @brief One hash-chain link and one circular LRU position in the fixed frame directory.
 */
struct Frame {
    /**
     * @brief Page address, next bucket entry and neighbors toward older and newer frames.
     */
    unsigned number_, chain_, older_, newer_;

    /**
     * @brief False until the complete replacement has passed validation or been written.
     */
    bool ready_;
};

/**
 * @brief Volume-local page cache and bulk loader. The volume lock serializes frame reuse.
 */
class Pages {
public:

    /**
     * @brief Start with no allocated page storage.
     */
    Pages() = default;

    /**
     * @brief Keep exclusive ownership of page slabs.
     * @param other Existing cache.
     */
    Pages(const Pages& other) = delete;

    /**
     * @brief Prevent replacing live cache ownership.
     * @param other Existing cache.
     */
    Pages& operator=(const Pages& other) = delete;

    /**
     * @brief Release all allocated slabs on volume close.
     */
    ~Pages();

    /**
     * @brief Report allocated page bytes separately from the inline directory.
     * @return Allocated slab sizes in bytes.
     */
    [[nodiscard]] Number Memory() const noexcept {
        return Number(allocated_) * slab_bytes_;
    }

    /**
     * @brief Bind the exclusive container and invalidate all old positions.
     * @param file Borrowed container until the store closes.
     * @param budget Validated per-volume LOG memory ceiling in bytes.
     * @param shared Optional aggregate slab allowance.
     */
    void Open(Container& file, Number budget, PageBudget* shared = nullptr) noexcept;

    /**
     * @brief Discard all frame identities on rollback without releasing reusable storage.
     */
    void Clear() noexcept;

    /**
     * @brief Validate a table's top node before exposing its reference.
     * @param run Published tree.
     * @param inspection Optional probe requesting validation of every immutable page.
     * @return Storage status.
     */
    int Verify(const Run& run, Inspection* inspection = nullptr);

    /**
     * @brief Descend through sparse separators to an exact or neighboring key.
     * @param run One immutable tree.
     * @param key Ordered probe.
     * @param direction Zero for exact, signed one for inclusive and two for exclusive.
     * @param cursor Receives the leaf row or an empty key at EOF.
     * @return Storage status.
     */
    int Seek(const Run& run, View key, int direction, Cursor& cursor);

    /**
     * @brief Advance an existing leaf iterator, possibly across a page boundary.
     * @param run Table containing the cursor.
     * @param cursor Updated in place.
     * @return Storage status.
     */
    int Advance(const Run& run, Cursor& cursor);

    /**
     * @brief Start a sequential, unpublished tree in a free physical interval.
     * @param first Absolute page number.
     * @param limit First protected page after this interval.
     */
    void Begin(unsigned first, unsigned limit) noexcept;

    /**
     * @brief Add one ordered leaf row.
     * @param key Unique binary key.
     * @param value Value, including empty secondary records.
     * @param removed Whether the key masks older trees.
     * @return Storage status.
     */
    int Append(View key, View value, bool removed);

    /**
     * @brief Finish leaves and produce successive parent levels.
     * @param result Receives the complete table on success.
     * @return Storage status.
     */
    int Finish(Run& result);

private:

    /**
     * @brief Promote a matching frame or reserve the globally oldest frame.
     * @param number Absolute page number.
     * @param reserve Allocate on a miss. When false, a miss always returns empty_.
     * @return Frame index, uncached_ for a full shared budget or empty_ on allocation failure.
     */
    unsigned Slot(unsigned number, bool reserve = true) noexcept;

    /**
     * @brief Answer a point probe from a previously verified resident leaf.
     * @param key Requested binary key.
     * @param hint Namespace slot owned by the immutable run cursor.
     * @param cursor Receives a matching record or an empty key for a proven miss.
     * @return False when a normal separator descent is needed.
     */
    [[nodiscard]] bool SeekCached(View key, std::size_t hint, Cursor& cursor) noexcept;

    /**
     * @brief Read a verified frame and check the caller's page interval.
     * @param run Owning tree.
     * @param number Absolute page number.
     * @param page Borrowed only until the next cache access.
     * @return Storage status.
     */
    int Load(const Run& run, unsigned number, const Page*& page);

    /**
     * @brief Write one full page without overwriting any committed range.
     * @return Storage status.
     */
    int Flush();

    /**
     * @brief Capture the current sealed leaf's first key before eviction.
     * @param number Absolute page number of the written leaf.
     */
    void RememberLeaf(unsigned number) noexcept;

    /**
     * @brief Locate an allocated frame by its compact directory index.
     * @param slot Valid index returned by Slot.
     * @return Writable page borrowed until the next cache access.
     */
    Page& At(unsigned slot) noexcept {
        return slabs_[slot / per_slab_][slot % per_slab_];
    }

    /**
     * @brief Reserve 34 MiB for the inline store, native I/O and mapping headroom.
     */
    static constexpr Number   reserved_bytes_ = Options::metadata_overhead_bytes_;
    static constexpr unsigned slab_bytes_     = 1U << 20;
    static constexpr unsigned per_slab_       = slab_bytes_ / sizeof(Page);
    static constexpr unsigned max_slabs_ =
        (Options::max_metadata_bytes_ - reserved_bytes_) / slab_bytes_;
    static constexpr unsigned empty_    = UINT32_MAX;
    static constexpr unsigned uncached_ = UINT32_MAX - 1;

    /**
     * @brief Uncached page for a workspace with no grant. Valid only until the next page read.
     */
    PageBudget* shared_ = nullptr;
    Page        scratch_;
    static_assert(sizeof(Page) == kPageSize && Options::min_metadata_bytes_ > reserved_bytes_);

    /**
     * @brief Lazy page slabs, collision chains and a ring from oldest to newest.
     */
    std::array<Page*, max_slabs_>             slabs_{};
    std::array<Frame, max_slabs_ * per_slab_> frames_;
    std::array<unsigned, 8192>                buckets_;

    /**
     * @brief Previously validated immutable leaf checksums, keyed by exact page address.
     * @details Zero forces a full scan. Pages outside this bounded prefix use the
     * ordinary validator. No leaf data or cursor survives eviction.
     */
    std::array<std::uint32_t, 65536> checked_;

    /**
     * @brief Allocated slab count, active frame count, frame limit and ring head.
     */
    unsigned allocated_ = 0, count_ = 0, capacity_ = 0, oldest_ = empty_;

    /**
     * @brief Borrowed striped file, active bulk output and its exclusive upper bound.
     */
    Container* file_ = nullptr;
    Run        output_;
    Page       building_;
    unsigned   limit_ = 0;

    /**
     * @brief Build level one alongside the leaves within the existing memory allowance.
     * @details A count above capacity selects the general verified scan for long separators.
     */
    std::array<Page, 8> parents_;
    unsigned            parent_count_ = 0;
};

}
}

#endif
