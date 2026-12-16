/**
 * @file inspection.h
 * @brief Private progress and repair policy shared by the offline reader and storage verifier.
 */

#ifndef STRATA_FS_INSPECTION_H
#define STRATA_FS_INSPECTION_H

#include <cstdint>

namespace XOS::Strata::Dev {
struct DoctorReport;
}

namespace XOS::Strata::Detail {

/**
 * @brief Stack-owned by a private inspection. Normal volume connections never install a probe.
 */
struct Inspection {
    /**
     * @brief Permit only verified root replacement and WAL publication during recovery.
     */
    bool repair_ = false;

    /**
     * @brief Validate even unrelated immutable pages for a full scan. A targeted
     * extraction still verifies every page it actually traverses.
     */
    bool full_ = true;

    /**
     * @brief Poll cancellation and periodically report work on the private reader thread.
     */
    bool (*step_)(void*) = nullptr;
    void* context_       = nullptr;

    /**
     * @brief Job-owned output for the content verifier, valid until the exclusive reader closes.
     */
    Dev::DoctorReport* report_ = nullptr;

    /**
     * @brief Running counts for page validation, damaged and repaired copies, and WAL replay.
     */
    std::uint64_t pages_ = 0, damaged_ = 0, repaired_ = 0, transactions_ = 0;

    /**
     * @brief Validate the next unit of work only while the owner permits it.
     * @return False when cancellation was requested.
     */
    [[nodiscard]] bool Step() const {
        return step_(context_);
    }
};

}

#endif
