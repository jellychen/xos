/**
 * @file profile.h
 * @brief Opt-in thread-local timing of durable write stages.
 */

#ifndef STRATA_FS_PROFILE_H
#define STRATA_FS_PROFILE_H

#include <chrono>
#include <cstdint>

namespace XOS::Strata::Detail {

/**
 * @brief Aggregate nanosecond counters for one synchronous benchmark scope.
 */
struct Profile {
    /**
     * @brief Pager commit time including the native sync, and time in the main-file sync alone.
     */
    std::uint64_t commit_ = 0, sync_ = 0;

    /**
     * @brief Time in metadata I/O and the enclosing tree construction, in nanoseconds.
     */
    std::uint64_t index_read_ = 0, index_write_ = 0, merge_ = 0;

    /**
     * @brief Host metadata byte counts, immutable trees consumed and pages emitted.
     */
    std::uint64_t index_read_bytes_ = 0, index_write_bytes_ = 0;
    std::uint64_t merge_inputs_ = 0, merge_pages_ = 0;

    /**
     * @brief Content write time, content bytes and host write calls.
     */
    std::uint64_t content_ = 0, bytes_ = 0, writes_ = 0;

    /**
     * @brief Raw payload bytes written from pinned input without an arena copy.
     */
    std::uint64_t borrowed_bytes_ = 0;

    /**
     * @brief Logical content reads across stripes, their bytes, slice hits and read-ahead groups.
     */
    std::uint64_t reads_ = 0, read_bytes_ = 0, slice_hits_ = 0, read_groups_ = 0;

    /**
     * @brief Read-ahead groups that replayed one or more verified deltas.
     */
    std::uint64_t delta_groups_ = 0;

    /**
     * @brief Read-ahead groups containing at least one compressed frame.
     */
    std::uint64_t compressed_groups_ = 0;

    /**
     * @brief Discontinuous host content runs and prior end offset, excluding metadata.
     */
    std::uint64_t runs_ = 0;
    std::int64_t  end_  = -1;

    /**
     * @brief Number of successful commit attempts and main-file sync requests.
     */
    std::uint64_t commits_ = 0, syncs_ = 0;

    /**
     * @brief Logical commits acknowledged by WAL append before a durable root rotation.
     */
    std::uint64_t wal_appends_ = 0;

    /**
     * @brief Pressure batches held behind an unpublished checkpoint until a barrier.
     */
    std::uint64_t private_commits_ = 0;

    /**
     * @brief Transaction count, total slots and largest prefix, including superseded slots.
     */
    std::uint64_t batches_ = 0, batch_files_ = 0, peak_batch_ = 0;

    /**
     * @brief Locked nanoseconds preparing file revisions and finishing their transaction.
     * @details Index reads and merges can occur in either stage and overlap these times.
     */
    std::uint64_t materialize_ = 0, finish_ = 0;

    /**
     * @brief Sparse writes removed by newer edits and complete pages rebuilt without base reads.
     */
    std::uint64_t shadowed_ = 0, covered_ = 0;

    /**
     * @brief Logical cursor calls made inside an immutable view operation.
     */
    std::uint64_t view_operations_ = 0;
};

/**
 * @brief Borrowed only during a synchronous benchmark. No cross-thread lifetime.
 */
inline thread_local Profile* current_profile = nullptr;

/**
 * @brief Timestamp active profiling regions without reading the clock on normal calls.
 * @return Steady nanoseconds or zero when profiling is inactive.
 */
inline std::uint64_t Timestamp() noexcept {
    if (!current_profile) {
        return 0;
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}

#endif
