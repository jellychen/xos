/**
 * @file entry.h
 * @brief Stable entry generations and sparse operation control.
 */

#ifndef CACHE_DISK_ENTRY_H
#define CACHE_DISK_ENTRY_H

#include "cache.h"
#include "io-queue.h"

#include <atomic>

namespace XOS::CacheDisk {

/**
 * @brief Shared physical entry returned by Cache::OpenOrCreate, Open or CreateEntry.
 * @details Releasing the shared pointer closes one reference. Jobs retain the generation.
 */
class Entry final : public std::enable_shared_from_this<Entry> {
public:

    /**
     * @brief Reclaims detached storage on final release.
     */
    ~Entry();

    /**
     * @brief Returns the original identifier even after Doom.
     * @return Key borrowed until final release.
     */
    [[nodiscard]] const std::string& Key() const noexcept;

    /**
     * @brief Detaches only this generation from future lookups.
     */
    void Doom();

    /**
     * @brief Looks up the pinned generation including detached data.
     * @return Current lengths and last use in Unix microseconds.
     */
    [[nodiscard]] EntryInfo Inspect() const;

    /**
     * @brief Reads a regular stream.
     * @param offset First byte.
     * @param length Maximum count.
     * @param stream Regular stream index.
     * @return Owned bytes, empty at EOF.
     */
    [[nodiscard]] std::string Read(std::int64_t offset, std::int64_t length, int stream = 0) const;

    /**
     * @brief Replaces bytes in a regular stream.
     * @param offset First byte.
     * @param data Borrowed bytes.
     * @param stream Regular stream index.
     * @param truncate Drop subsequent bytes when true.
     * @return Number of bytes written.
     */
    std::size_t
    Write(std::int64_t offset, std::string_view data, int stream = 0, bool truncate = false);

    /**
     * @brief Schedules a read that survives release of the caller's handle.
     * @param queue Worker retaining this generation until completion.
     * @param offset First byte.
     * @param length Maximum byte count.
     * @param stream Regular stream index.
     * @return Future carrying owned bytes or a storage error.
     */
    [[nodiscard]] std::future<std::string>
    ReadAsync(IoQueue& queue, std::int64_t offset, std::int64_t length, int stream = 0);

    /**
     * @brief Schedules an owning regular write.
     * @param queue Worker retaining this generation until completion.
     * @param offset First byte.
     * @param data Owned replacement bytes.
     * @param stream Regular stream index.
     * @param truncate Drop the suffix when true.
     * @return Future carrying the committed byte count or an error.
     */
    [[nodiscard]] std::future<std::size_t> WriteAsync(
        IoQueue&     queue,
        std::int64_t offset,
        std::string  data,
        int          stream   = 0,
        bool         truncate = false);

    /**
     * @brief Tests whether sparse access has been established.
     * @return True for a sparse entry.
     */
    [[nodiscard]] bool CouldBeSparse() const;

    /**
     * @brief Persists an optional two-bit index hint.
     * @param hint Value in the range zero to three.
     * @throws std::invalid_argument On larger values.
     */
    void SetHint(std::uint8_t hint);

    /**
     * @brief Reads consecutive bytes up to the first hole.
     * @param offset First byte.
     * @param length Maximum count.
     * @return Owned sparse data.
     */
    [[nodiscard]] std::string ReadSparse(std::int64_t offset, std::int64_t length);

    /**
     * @brief Writes sparse bytes without filling holes.
     * @param offset First byte.
     * @param data Borrowed nonempty bytes.
     * @return Number of bytes written.
     */
    std::size_t WriteSparse(std::int64_t offset, std::string_view data);

    /**
     * @brief Finds the first stored interval in a window.
     * @param offset First byte.
     * @param length Window size.
     * @return Start and length, or nullopt when unavailable.
     */
    [[nodiscard]] std::optional<Cache::Range> Available(std::int64_t offset, std::int64_t length);

    /**
     * @brief Queues a cancellable sparse read.
     * @param queue Worker retaining this generation through completion.
     * @param offset First byte.
     * @param length Maximum count.
     * @return Future containing bytes or the operation error.
     */
    [[nodiscard]] std::future<std::string>
    ReadSparseAsync(IoQueue& queue, std::int64_t offset, std::int64_t length);

    /**
     * @brief Queues a cancellable sparse replacement.
     * @param queue Worker retaining this generation through completion.
     * @param offset First byte.
     * @param data Owned bytes transferred to the job.
     * @return Future containing written length or the operation error.
     */
    [[nodiscard]] std::future<std::size_t>
    WriteSparseAsync(IoQueue& queue, std::int64_t offset, std::string data);

    /**
     * @brief Queues a cancellable sparse range query.
     * @param queue Worker retaining this generation through completion.
     * @param offset First byte.
     * @param length Window size.
     * @return Future containing the clipped range or operation error.
     */
    [[nodiscard]] std::future<std::optional<Cache::Range>>
    AvailableAsync(IoQueue& queue, std::int64_t offset, std::int64_t length);

    /**
     * @brief Requests cooperative cancellation without discarding completion.
     */
    void CancelSparseIO();

    /**
     * @brief Checks whether another sparse operation may start.
     * @return False until the pending operation has finished or rolled back.
     */
    [[nodiscard]] bool ReadyForSparseIO() const;

    /**
     * @brief Subscribes to completion of the current sparse operation.
     * @return Already ready when idle, otherwise signaled after commit or rollback.
     */
    [[nodiscard]] std::shared_future<void> WhenReady() const;

    /**
     * @brief Sets the timestamp used by time-range tests without touching LRU order.
     * @param time Unix microseconds.
     */
    void SetLastUsedTimeForTest(std::int64_t time);

private:

    friend class Cache;

    /**
     * @brief Binds a private cache view to a generation after registration.
     * @param cache Shared storage owner.
     * @param key Original public identifier.
     */
    Entry(const Cache& cache, std::string_view key);

    /**
     * @brief Reserves the sole sparse operation slot.
     * @return Cancellation flag whose last release frees the slot.
     * @throws std::logic_error When another sparse operation is pending.
     */
    std::shared_ptr<std::atomic<bool>> Reserve();

    /**
     * @brief Generation-bound cache view, private to this handle.
     */
    mutable Cache view_;

    /**
     * @brief Binary public key unaffected by detachment.
     */
    const std::string key_;

    /**
     * @brief Guards the weak pending-operation token.
     */
    mutable std::mutex gate_;

    /**
     * @brief Shared cancellation signal for queued work on this generation.
     */
    std::weak_ptr<std::atomic<bool>> pending_;

    /**
     * @brief Completion of the latest sparse reservation, shared by all waiters.
     */
    std::shared_future<void> ready_;
};

}

#endif
