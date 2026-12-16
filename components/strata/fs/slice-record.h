/**
 * @file slice-record.h
 * @brief In-memory checkpoints of the persisted page hash for bounded range verification.
 */

#ifndef STRATA_FS_SLICE_RECORD_H
#define STRATA_FS_SLICE_RECORD_H

#include "database/record.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>

namespace XOS::Strata::Detail {

/**
 * @brief Independent page hash chains processed together on sequential transfers.
 */
inline constexpr std::size_t kPageGroup = 4;

/**
 * @brief Hash boundaries and a physical location bound to a single verified immutable page.
 */
struct SliceRecord {
    /**
     * @brief Checkpoint spacing. Every nonfinal chunk ends at a complete hash word.
     */
    static constexpr std::size_t width_ = 4096;

    /**
     * @brief Independent Zstandard frames cover two complete hash intervals.
     */
    static constexpr std::size_t frame_bytes_ = 2 * width_;

    /**
     * @brief Byte ends within a compressed payload smaller than 64 KiB. Zero first end means raw.
     */
    std::array<std::uint16_t, 65536 / frame_bytes_> ends_{};

    /**
     * @brief Exact nonzero prefix hashed by the writer, and its stored byte count.
     * @details Neither value includes the implicit zero suffix of a trimmed page.
     */
    std::uint32_t length_ = 0, stored_ = 0;

    /**
     * @brief Restrict the accelerator to logical page sizes covered by the hash table.
     * @param span Configured page size in bytes.
     * @return Whether every boundary fits this record and has a known starting state.
     */
    static bool Supports(Number span) noexcept {
        return span > static_cast<Number>(width_) && span <= 65536 && !(span % width_);
    }

    /**
     * @brief Negative page means unpublished. Offset is relative to the content arena.
     */
    Number page_ = -1, offset_ = 0;

    /**
     * @brief A write transaction also invalidates addresses moved by compaction or GC.
     */
    std::uint64_t epoch_ = 0;

    /**
     * @brief State after each 4 KiB slice. The last state matches the on-disk fingerprint.
     */
    std::array<std::uint64_t, 65536 / width_> states_{};
};

/**
 * @brief Own the optional per-revision index. Allocation failures leave normal reads available.
 */
class SliceIndex {
public:

    /**
     * @brief Start without a reservation.
     */
    SliceIndex() = default;

    /**
     * @brief A file revision exclusively owns its records.
     * @param other Source index.
     */
    SliceIndex(const SliceIndex& other) = delete;

    /**
     * @brief Prevent assignment of borrowed physical addresses.
     * @param other Source index.
     * @return Assignment is disabled.
     */
    SliceIndex& operator=(const SliceIndex& other) = delete;

    /**
     * @brief Release all records when the owning read cache is destroyed.
     */
    ~SliceIndex() {
        Clear();
    }

    /**
     * @brief Return the allocation to the shared cache budget.
     */
    void Clear() noexcept {
        delete[] window_;
        window_ = nullptr;
        first_  = -1;
        delete[] entries_;
        entries_ = nullptr;
        count_   = 0;
    }

    /**
     * @brief Reserve up to one MiB for an empty index.
     * @param bytes Budget available after complete images and retained slabs.
     * @param span Page size, used to fit the optional read-ahead window in the same reservation.
     * @return Whether the reservation succeeded.
     */
    [[nodiscard]] bool Reserve(std::size_t bytes, std::size_t span) noexcept {
        if (entries_ || bytes < sizeof(SliceRecord) || bytes > 1 << 20) {
            return false;
        }

        /*
         * Never claim capacity beyond the content cache. A small budget or
         * failed window allocation leaves the ordinary range index available.
         */
        const auto width = kPageGroup * span;
        if (bytes >= width + span) {
            window_ = new (std::nothrow) unsigned char[width];
            if (window_) {
                bytes -= width;
            }
        }
        const auto count = bytes / sizeof(SliceRecord);
        entries_         = new (std::nothrow) SliceRecord[count];
        if (!entries_) {
            Clear();
            return false;
        }
        count_ = count;
        return true;
    }

    /**
     * @brief Obtain a slot without allocating or resolving collisions.
     * @param page Logical page within the current revision.
     * @return Borrowed record or null before a successful reservation.
     */
    [[nodiscard]] SliceRecord* Slot(Number page) noexcept {
        return count_ ? &entries_[static_cast<std::size_t>(page) % count_] : nullptr;
    }

    /**
     * @brief Check that a complete speculative group fits in the grant.
     * @return True if the index owns a read-ahead window.
     */
    [[nodiscard]] bool CanPrefetch() const noexcept {
        return window_ != nullptr;
    }

    /**
     * @brief Look up previously verified read-ahead bytes.
     * @param page Logical page in the same immutable revision.
     * @param span Page size in bytes.
     * @return Borrowed page start or null on a miss.
     */
    [[nodiscard]] const unsigned char* Find(Number page, Number span) const noexcept {
        if (first_ < 0 || page < first_ || page - first_ >= static_cast<Number>(kPageGroup)) {
            return nullptr;
        }
        return window_ + (page - first_) * span;
    }

    /**
     * @brief Invalidate the prior window before starting another speculative read.
     * @return Borrowed writable space for a group or null if disabled.
     */
    [[nodiscard]] unsigned char* Prepare() noexcept {
        first_ = -1;
        return window_;
    }

    /**
     * @brief Expose the group only after all its payloads have been verified.
     * @param first First logical page of the group.
     */
    void Publish(Number first) noexcept {
        first_ = first;
    }

private:

    /**
     * @brief Optional sequential read buffer and verified start.
     */
    unsigned char* window_ = nullptr;
    Number         first_  = -1;

    /**
     * @brief Fixed-capacity owned allocation and number of direct-mapped records.
     */
    SliceRecord* entries_ = nullptr;
    std::size_t  count_   = 0;
};

}

#endif
