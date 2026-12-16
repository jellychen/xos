/**
 * @file options.h
 * @brief Volume geometry, workspace snapshots and memory budgets.
 */

#ifndef STRATA_FS_OPTIONS_H
#define STRATA_FS_OPTIONS_H

#include <cstdint>

namespace XOS::Strata {

/**
 * @brief Select the on-disk metadata format for both creation and reopening.
 */
enum class MetadataBackend : std::uint8_t {
    /**
     * @brief Existing rollback-journal volumes using the embedded SQLite B-tree.
     */
    SQLITE,

    /**
     * @brief Checksummed append log with a bounded memory index and immutable disk trees.
     */
    LOG
};

/**
 * @brief Query the metadata formats compiled into the Strata target.
 * @param backend Requested on-disk format.
 * @return True when this build can open and create the requested format.
 */
[[nodiscard]] constexpr bool SupportsBackend(MetadataBackend backend) noexcept {
#ifndef STRATA_NO_METADATA
    if (backend == MetadataBackend::LOG) {
        return true;
    }
#endif
#ifndef STRATA_NO_SQLITE
    if (backend == MetadataBackend::SQLITE) {
        return true;
    }
#endif
    return false;
}

/**
 * @brief Volume defaults. A block holds an integral number of pages.
 * @details New LOG workspaces buffer ordinary writes and publish complete groups.
 * Unsynchronized edits can be lost on interruption. Check Flush or Fsync for durability.
 * See ../OPTIONS.md for creation limits, session settings and recovery guarantees.
 */
struct Options {
    /**
     * @brief Default content cache and workspace overwrite limits, allocated on demand.
     */
    static constexpr std::int64_t default_cache_bytes_ = 128LL << 20;

    /**
     * @brief Hard ceiling for decoded content across all workspaces on one volume.
     */
    static constexpr std::int64_t max_cache_bytes_ = 512LL << 20;

    /**
     * @brief Apply a stored cache policy without changing the original configuration record.
     * @param configured The original 128 MiB default selects automatic sizing. Zero disables it.
     * @param budget Shared volume budget, or the size tier of a standalone volume.
     * @return Allowed bytes after applying any smaller explicit cap.
     */
    [[nodiscard]] static constexpr std::int64_t CacheCeiling(
        std::int64_t configured,
        std::int64_t budget) noexcept {
        const auto limit = budget < max_cache_bytes_ ? budget : max_cache_bytes_;
        return configured == default_cache_bytes_ || configured > limit ? limit : configured;
    }

    /**
     * @brief Choose a lazy content cache budget from the committed container length.
     * @param bytes Minimum host length containing the published streams, in bytes.
     * @param configured Original volume setting, including legacy volumes.
     * @return Aggregate budget in bytes. Thresholds are strictly greater than 10 and 50 GiB.
     */
    [[nodiscard]] static constexpr std::int64_t CacheBudget(
        std::int64_t bytes,
        std::int64_t configured = default_cache_bytes_) noexcept {
        const auto tier = bytes > (50LL << 30)   ? max_cache_bytes_
                          : bytes > (10LL << 30) ? 256LL << 20
                                                 : default_cache_bytes_;
        return CacheCeiling(configured, tier);
    }

    /**
     * @brief Logical segment size in bytes, up to 1 GiB.
     */
    std::int64_t block_size_ = 16 * 1024 * 1024;

    /**
     * @brief Physical copy-on-write unit in bytes, 512 bytes through 16 MiB.
     */
    std::int64_t page_size_ = 64 * 1024;

    /**
     * @brief Maximum number of workspace snapshots in addition to the mutable live view.
     */
    std::int64_t retention_ = 64;

    /**
     * @brief Compression level for new payloads. Zero disables compression.
     */
    int compression_ = 3;

    /**
     * @brief The default follows the volume size. Other values cap the tier. Zero disables caching.
     */
    std::int64_t cache_bytes_ = default_cache_bytes_;

    /**
     * @brief Automatic metadata budget in 8 KiB units. Zero leaves pages for reuse.
     */
    std::int64_t reclaim_pages_ = 128;

    /**
     * @brief Maximum logical size of a single regular file, in bytes.
     */
    std::int64_t max_file_size_ = 1LL << 44;

    /**
     * @brief Sum of live regular file sizes, including holes, in bytes.
     */
    std::int64_t max_volume_size_ = 1LL << 50;

    /**
     * @brief Maximum number of live regular paths. Directories do not consume this quota.
     */
    std::int64_t max_files_ = 10000000;

    /**
     * @brief Per-open budget for sparse edit records and their input bytes. Zero disables sorting.
     */
    std::int64_t edit_bytes_ = 8 * 1024 * 1024;

    /**
     * @brief Per-open contiguous payload write limit. Zero disables physical write combining.
     */
    std::int64_t flush_bytes_ = 1024 * 1024;

    /**
     * @brief Enable workspace writes with the selected WAL or in-memory buffering policy.
     * @details Unpublished writes can be lost. Check Flush or Fsync for a durable boundary.
     */
    bool workspace_ = true;

    /**
     * @brief Per-open budget for WAL payloads or unsubmitted buffered workspace writes.
     * @details A new aligned stream may stage one cache-resident prefix in a private
     * transaction before filling this budget again. Both portions remain pending
     * until the joint commit. Repeated overwrites of the same data can
     * reclaim space without extending the deadline. Check Flush or Fsync for errors.
     * Large groups can retain independent compressed small images. Each costs at least
     * a quarter of the logical size to bound expansion during publication.
     * Immediate sessions always report zero. Close drains its writer only.
     */
    std::int64_t writeback_bytes_ = default_cache_bytes_;

    /**
     * @brief Target delay from the first pending write to background commit, in milliseconds.
     * @details Zero disables the timer. Flush and Fsync still drain writes and namespace changes.
     */
    std::int64_t writeback_interval_ms_ = 1000;

    /**
     * @brief Default idle interval for physical and logical maintenance in milliseconds.
     */
    static constexpr std::int64_t default_gc_interval_ms_ = 60000;

    /**
     * @brief Per-open interval for automatic collection. Zero keeps only explicit requests.
     */
    std::int64_t gc_interval_ms_ = default_gc_interval_ms_;

    /**
     * @brief Disable disk journaling and automatic sync for disposable benchmarks only.
     * @details Requires workspace mode. A crash can corrupt the entire volume and snapshots.
     * Requires a dedicated strata_unsafe_bench build and is never persisted.
     */
    bool unsafe_no_sync_ = false;

    /**
     * @brief Maximum namespace mutations per shared workspace transaction.
     * @details Values zero and one request immediate metadata commits. Grouped
     * mutations share the first-write deadline and are visible before durability.
     */
    std::int64_t metadata_batch_size_ = 2048;

    /**
     * @brief Limit on detached segments per pass, further bounded by eight segments and 64 leaves.
     * @details Zero selects eager reclamation for new truncations.
     */
    std::int64_t reclaim_segments_ = 8;

    /**
     * @brief Use checksummed LOG volumes by default when the backend is built.
     * @details Reopen existing SQLite volumes explicitly. No format conversion occurs.
     */
#ifdef STRATA_NO_METADATA
    MetadataBackend metadata_backend_ = MetadataBackend::SQLITE;
#else
    MetadataBackend metadata_backend_ = MetadataBackend::LOG;
#endif

    /**
     * @brief Create packed LOG volumes. False creates compatibility M3 stripes.
     * @details Existing volumes always restore the layout from their validated roots.
     */
    bool packed_log_ = true;

    /**
     * @brief Use Zstandard for new compressed M4 volumes when compiled.
     * @details False selects DEFLATE. Existing volumes keep their recorded codec.
     */
#ifdef STRATA_HAS_ZSTD
    bool zstd_ = true;
#else
    bool zstd_ = false;
#endif

    /**
     * @brief Reuse shifted binary and text fragments with verified byte comparisons.
     * @details Packed LOG only. Up to 8 MiB of transient hints. Disabling search does
     * not affect decoding existing pages. Exact whole-page sharing is independent.
     */
    bool span_deduplication_ = true;

    /**
     * @brief Maximum redo bytes before rotating to disk pages. Zero selects the 4 MiB cap.
     */
    std::int64_t metadata_checkpoint_bytes_ = 4LL << 20;

    /**
     * @brief Optional per-open read-only mapping, up to 2 MiB. Zero uses native reads.
     * @details Use only on stable local storage. Mapped I/O faults can terminate the process.
     */
    std::int64_t mapped_read_bytes_ = 0;

    /**
     * @brief Per-open LOG metadata budget including the write arena and cached B+ tree pages.
     * @details Accepts 64 through 128 MiB. Page storage grows on demand in whole MiB.
     * The SQLite backend uses its own pager settings.
     */
    static constexpr std::int64_t min_metadata_bytes_    = 64LL << 20;
    static constexpr std::int64_t max_metadata_bytes_    = 128LL << 20;
    std::int64_t                  metadata_memory_bytes_ = max_metadata_bytes_;

    /**
     * @brief LOG reserves space for the private transaction tree and I/O before caching pages.
     */
    static constexpr std::int64_t metadata_overhead_bytes_ = 34LL << 20;
    static constexpr std::int64_t default_metadata_cache_bytes_ =
        max_metadata_bytes_ - metadata_overhead_bytes_;

    /**
     * @brief Append ordinary LOG workspace mutations to the host WAL before returning.
     * @details Bypasses the in-process edit buffer. Flush, Fsync, snapshots, rollback
     * and shutdown still wait for durable publication. A system crash can lose the tail.
     * The writeback byte limit bounds unchecked payloads, and the timer seals a group.
     * Leave false to combine edits in memory and synchronize complete groups.
     * Disabling per-request WAL keeps ordered commits and spill recovery enabled.
     */
    bool log_wal_ = false;

    /**
     * @brief Maximum pending writeback slots, from 1 through 65536.
     * @details All slots share the byte budget. A full overwrite crossing a slice can
     * retain its predecessor in another slot. The oldest pending slot sets the timer.
     * Compressible replacements can fit more slots within the same byte limit.
     * Slots and the name index grow on demand.
     */
    std::int64_t writeback_files_ = 65536;

    /**
     * @brief Maximum unpublished payload for LOG spills and branch changes.
     * @details Ordinary spills use at most four writeback buffers and require a
     * budget of at least one. Buffered branch operations may use any positive
     * budget. Zero disables both paths without disabling explicit per-request WAL.
     * Large spills can stage private trees whose unsynchronized tail is
     * discarded on restart. This does not reserve payload RAM. Flush, Fsync
     * and shutdown seal the group.
     */
    std::int64_t spill_wal_bytes_ = 256LL << 20;

    /**
     * @brief Sample eligible Zstandard pages at level one and the configured level.
     * @details Keep the smaller representation and reuse its level for the next 63 pages.
     */
    bool adaptive_compression_ = true;

    /**
     * @brief Decode and verify adjacent compressed pages in the existing read-ahead window.
     * @details Session-only. Only large sequential descriptor reads can use this path.
     */
    bool compressed_readahead_ = true;

    /**
     * @brief Target slot count per pressure or timed writeback, zero disables slicing.
     * @details Accepts 0 through 65536. An ordered prefix may grow to cover dependent
     * rewrites and at least one sixteenth of the backlog. Explicit barriers drain all.
     */
    std::int64_t writeback_slice_files_ = 4096;

    /**
     * @brief Allow adaptive 64 KiB Zstandard pages to contain independent 8 KiB frames.
     * @details Write preference for this session. Readers accept either representation.
     */
    bool seekable_compression_ = true;

    /**
     * @brief Allow large independent Zstandard frames to share the host CPU pool.
     * @details Session-only. Hosts without parallel dispatch use the serial codec.
     */
    bool parallel_frames_ = true;

    /**
     * @brief Use a 1 KiB codec probe for larger payloads and compress shorter ones once.
     * @details Session-only. Disable to select the legacy byte-frequency sampler.
     */
    bool prefix_probe_ = true;
};

}

#endif
