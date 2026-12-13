/**
 * @file descriptor-table.h
 * @brief Sparse per-process descriptors with stable slots and bitmap lookup.
 */

#ifndef MINIOS_PROCESS_DESCRIPTOR_TABLE_H
#define MINIOS_PROCESS_DESCRIPTOR_TABLE_H

#include "process/descriptor-region.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Stores common low descriptors inline and allocates higher ranges on demand.
 * @details An empty zero-initialized table owns no frames. CPU 0 serializes mutations.
 */
class DescriptorTable {
public:

    /**
     * @brief Returns whether fd names an occupied slot, including bounds checking.
     */
    [[nodiscard]] bool Contains(uint64_t fd) const noexcept {
        if (fd >= kDescriptorCount) {
            return false;
        }

        const uint64_t bit = uint64_t{1} << (fd % kBits);
        if (fd < kDefaultDescriptors) {
            return occupied_[fd / kBits] & bit;
        }

        const auto* region =
            directory_ ? directory_->regions_[fd / DescriptorRegion::kSpan] : nullptr;
        return region && (region->occupied_[(fd % DescriptorRegion::kSpan) / kBits] & bit);
    }

    /**
     * @brief Borrows a slot known to be occupied or backed by a reserved frame.
     */
    [[nodiscard]] Descriptor& operator[](unsigned fd) noexcept {
        if (fd < kInline) {
            return low_[fd];
        }

        return Page(fd)[fd % kSlots];
    }

    /**
     * @brief Borrows an occupied slot without allocating backing storage.
     */
    [[nodiscard]] const Descriptor& operator[](unsigned fd) const noexcept {
        if (fd < kInline) {
            return low_[fd];
        }

        return Page(fd)[fd % kSlots];
    }

    /**
     * @brief Finds the first matching bit at or above a minimum descriptor number.
     * @param first Lowest candidate slot.
     * @param occupied Search occupied slots for inheritance or empty slots for allocation.
     * @return Slot index, or kDescriptorCount if none matched.
     */
    [[nodiscard]] unsigned Find(unsigned first, bool occupied) const noexcept;

    /**
     * @brief Populates a free slot, claiming its backing page before taking a reference.
     * @return False if the slot cannot be backed without changing existing descriptors.
     */
    [[nodiscard]] bool Install(unsigned fd, OpenDescription& file, unsigned flags) noexcept;

    /**
     * @brief Releases an occupied slot and reclaims unused backing storage.
     * @param fd Occupied slot number.
     * @param replacement Optional existing description for an infallible dup2 replacement.
     * @return Whether the previous description lost its final reference.
     */
    bool Reset(unsigned fd, OpenDescription* replacement = nullptr) noexcept;

private:

    /**
     * @brief Descriptor prefix stored without allocating a page.
     */
    static constexpr unsigned kInline = 16;

    /**
     * @brief Descriptor indices represented by one occupancy word.
     */
    static constexpr unsigned kBits = 64;

    /**
     * @brief Descriptors fitting in one allocated page.
     */
    static constexpr unsigned kSlots = 4096 / sizeof(Descriptor);
    static_assert(kDescriptorCount % kSlots == 0 && kSlots % kBits == 0 && kInline < kBits);

    /**
     * @brief Standard streams and frequently used low slots.
     */
    Descriptor low_[kInline];

    /**
     * @brief One bit per installed descriptor, independent of frame presence.
     */
    uint64_t occupied_[kDefaultDescriptors / kBits];

    /**
     * @brief Each sparse range maps one physical frame. Range zero excludes low slots.
     */
    Descriptor* pages_[kDefaultDescriptors / kSlots];

    /**
     * @brief Optional root and a lower bound on the first available slot.
     */
    DescriptorDirectory* directory_;

    /**
     * @brief Lowest candidate for the next free descriptor search.
     */
    unsigned next_;

    /**
     * @brief Returns the frame for an already reserved slot.
     */
    Descriptor* Page(unsigned fd) const noexcept {
        if (fd < kDefaultDescriptors) {
            return pages_[fd / kSlots];
        }

        return directory_->regions_[fd / DescriptorRegion::kSpan]
            ->pages_[(fd % DescriptorRegion::kSpan) / kSlots];
    }

    /**
     * @brief Removes empty directory levels after rollback or final close.
     */
    void Prune(unsigned fd) noexcept;
};

}  // namespace XOS::MiniOS::Detail

#endif
