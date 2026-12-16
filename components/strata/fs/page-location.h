/**
 * @file page-location.h
 * @brief Non-owning descriptor hint for a verified, complete one-page file.
 */

#ifndef STRATA_FS_PAGE_LOCATION_H
#define STRATA_FS_PAGE_LOCATION_H

#include "database/record.h"
#include "version.h"

namespace XOS::Strata::Detail {

/**
 * @brief A location is valid only in its original even descriptor generation.
 */
struct PageLocation {
    /**
     * @brief Odd by default so an empty hint cannot match a stable read epoch.
     */
    std::uint64_t epoch_ = 1;

    /**
     * @brief Physical payload position and expected plaintext fingerprint.
     */
    Number offset_ = 0, fingerprint_ = 0;

    /**
     * @brief Optional immutable frame ticket, checked separately from the file generation.
     */
    std::uint64_t frame_ = 0;

    /**
     * @brief Exact encoded and decoded lengths for a single independent frame.
     */
    std::uint32_t stored_ = 0, size_ = 0;

    /**
     * @brief Only the fields consumed by ordinary reads and the writeback buffer.
     */
    Number version_ = 0, identity_ = 0;
    int    mode_ = 0;

    /**
     * @brief Low bits of the saved fingerprint when the live revision already counts as different.
     * @details A mismatch proves a difference. Zero and collisions require normal comparison.
     */
    std::uint32_t baseline_tag_ = 0;

    /**
     * @brief Bind an ordinary small-file head to the checked stable epoch.
     * @param head Current unencrypted file, with a length fitting the hint.
     * @param epoch Stable descriptor generation of the lookup.
     */
    void Capture(const Version& head, std::uint64_t epoch) noexcept {
        epoch_    = epoch;
        size_     = static_cast<std::uint32_t>(head.size_);
        version_  = head.version_;
        identity_ = head.identity_;
        mode_     = head.mode_;
    }

    /**
     * @brief Reuse only the fields needed before reading or staging an ordinary file.
     * @param head Receives a partial head, never a result for Stat or History.
     * @param epoch Current descriptor generation.
     * @return True if unchanged since capture.
     */
    [[nodiscard]] bool Lookup(Version& head, std::uint64_t epoch) const noexcept {
        if (!version_ || epoch_ != epoch || (epoch & 1)) {
            return false;
        }
        head.version_  = version_;
        head.identity_ = identity_;
        head.size_     = size_;
        head.mode_     = mode_;
        return true;
    }
};

}

#endif
