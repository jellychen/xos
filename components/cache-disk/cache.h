/**
 * @file cache.h
 * @brief Persistent binary entries with independent streams and sparse ranges.
 */

#ifndef CACHE_DISK_CACHE_H
#define CACHE_DISK_CACHE_H

#include "io-queue.h"
#include "stats.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace XOS::CacheDisk {

class Entry;
class Iterator;

namespace Detail {
struct Database;
}

/**
 * @brief Immutable-by-copy snapshot returned by Cache::Inspect.
 */
struct EntryInfo {
    /**
     * @brief Logical lengths of the three regular streams in bytes.
     */
    std::array<std::int64_t, 3> sizes_;

    /**
     * @brief Stored sparse bytes excluding holes.
     */
    std::int64_t sparse_bytes_;

    /**
     * @brief Last read or write in Unix microseconds.
     */
    std::int64_t last_used_;
};

/**
 * @brief Thread-safe cache with synchronous and queued operations. Finish all calls before
 * destruction.
 * @details Keys and values are borrowed for one call. Results own their bytes.
 * Storage failures throw std::runtime_error. Invalid keys, streams and ranges
 * throw std::invalid_argument. Writes exceeding capacity throw std::length_error.
 * @code
 * XOS::CacheDisk::Cache cache(directory);
 * cache.Put("item", "value");
 * auto value = cache.Get("item");
 * @endcode
 */
class Cache {
public:

    /**
     * @brief First available byte and contiguous byte count.
     */
    using Range = std::pair<std::int64_t, std::int64_t>;

    /**
     * @brief Opens or creates a cache and enforces the initial budget.
     * @param directory Writable local directory, created as needed.
     * @param capacity Logical bytes including keys. Zero selects automatic sizing.
     * @throws std::runtime_error If storage cannot be opened or initialized.
     * @throws std::invalid_argument On an invalid capacity.
     */
    explicit Cache(const std::filesystem::path& directory, std::int64_t capacity = 256LL << 20);

    /**
     * @brief Releases this reference. Entries and pending operations retain their own.
     */
    ~Cache() = default;

    /**
     * @brief Creates an isolated volatile backend with the same API as a disk cache.
     * @param capacity Logical byte limit, zero selects the default.
     * @return Cache retaining its data until the last reference is released.
     */
    [[nodiscard]] static Cache Memory(std::int64_t capacity = 32LL << 20);

    /**
     * @brief Replaces one complete stream and preserves the others.
     * @param key Nonempty binary identifier.
     * @param data Replacement bytes, possibly empty.
     * @param stream Regular stream index from zero to two.
     */
    void Put(std::string_view key, std::string_view data, int stream = 0);

    /**
     * @brief Reads a whole regular stream and refreshes recency.
     * @param key Nonempty binary identifier.
     * @param stream Regular stream index from zero to two.
     * @return Owned bytes, possibly empty, or nullopt for a missing key.
     */
    [[nodiscard]] std::optional<std::string> Get(std::string_view key, int stream = 0);

    /**
     * @brief Writes a regular stream, filling gaps with logical zero bytes.
     * @param key Nonempty binary identifier, created on demand.
     * @param offset Nonnegative starting byte.
     * @param data Replacement bytes.
     * @param stream Regular stream index from zero to two.
     * @param truncate Discard any suffix after the replacement.
     */
    void Write(
        std::string_view key,
        std::int64_t     offset,
        std::string_view data,
        int              stream   = 0,
        bool             truncate = false);

    /**
     * @brief Reads up to the regular stream end.
     * @param key Nonempty binary identifier.
     * @param offset Nonnegative starting byte.
     * @param length Maximum byte count.
     * @param stream Regular stream index from zero to two.
     * @return Owned bytes, empty at EOF, or nullopt for a missing key.
     */
    [[nodiscard]] std::optional<std::string>
    Read(std::string_view key, std::int64_t offset, std::int64_t length, int stream = 0);

    /**
     * @brief Adds or overwrites sparse bytes without charging gaps.
     * @param key Nonempty binary identifier.
     * @param offset Nonnegative starting byte.
     * @param data Nonempty replacement bytes.
     */
    void WriteSparse(std::string_view key, std::int64_t offset, std::string_view data);

    /**
     * @brief Reads only consecutive sparse bytes beginning at the offset.
     * @param key Nonempty binary identifier.
     * @param offset Nonnegative starting byte.
     * @param length Maximum byte count.
     * @return Owned bytes, empty at a hole, or nullopt for a missing key.
     */
    [[nodiscard]] std::optional<std::string>
    ReadSparse(std::string_view key, std::int64_t offset, std::int64_t length);

    /**
     * @brief Locates the first contiguous sparse run in a window.
     * @param key Nonempty binary identifier.
     * @param offset Nonnegative window start.
     * @param length Window size in bytes.
     * @return Clipped range or nullopt when no bytes are present.
     */
    [[nodiscard]] std::optional<Range>
    Available(std::string_view key, std::int64_t offset, std::int64_t length);

    /**
     * @brief Deletes all streams for a key.
     * @param key Nonempty binary identifier.
     * @return True if the entry existed.
     */
    bool Remove(std::string_view key);

    /**
     * @brief Lists entries from most to least recently used without touching them.
     * @return Owned snapshot of binary keys.
     */
    [[nodiscard]] std::vector<std::string> Keys() const;

    /**
     * @brief Measures logical bytes by last access time.
     * @param begin Inclusive Unix microseconds.
     * @param end Exclusive Unix microseconds.
     * @return Total key, regular stream and stored sparse bytes.
     */
    [[nodiscard]] std::int64_t Size(std::int64_t begin = INT64_MIN, std::int64_t end = INT64_MAX)
        const;

    /**
     * @brief Deletes entries by last access time.
     * @param begin Inclusive Unix microseconds.
     * @param end Exclusive Unix microseconds.
     */
    void Clear(std::int64_t begin = INT64_MIN, std::int64_t end = INT64_MAX);

    /**
     * @brief Changes the shared budget and immediately evicts oldest entries.
     * @param capacity Logical bytes including keys. Zero selects the minimum.
     */
    void Resize(std::int64_t capacity);

    /**
     * @brief Looks up lengths and recency without loading data or refreshing the entry.
     * @param key Nonempty binary identifier.
     * @return Metadata snapshot or nullopt for a missing key.
     */
    [[nodiscard]] std::optional<EntryInfo> Inspect(std::string_view key) const;

    /**
     * @brief Refreshes recency after an external cache hit.
     * @param key Nonempty binary identifier.
     * @return False when the key is missing.
     */
    [[nodiscard]] bool Touch(std::string_view key);

    /**
     * @brief Creates an empty entry only if the key is absent.
     * @param key Nonempty binary identifier.
     * @return True on creation, false when already present.
     * @throws std::length_error If the key exceeds capacity.
     */
    [[nodiscard]] bool Create(std::string_view key);

    /**
     * @brief Counts all keys without materializing them.
     * @return Number of resident entries.
     */
    [[nodiscard]] std::int64_t Count() const;

    /**
     * @brief Reads the current shared cache budget.
     * @return Logical capacity in bytes.
     */
    [[nodiscard]] std::int64_t Capacity() const;

    /**
     * @brief Opens an existing generation without creating a missing key.
     * @param key Nonempty binary identifier.
     * @return Shared handle or null on a miss.
     */
    [[nodiscard]] std::shared_ptr<Entry> Open(std::string_view key);

    /**
     * @brief Creates a new generation only when the key is absent.
     * @param key Nonempty binary identifier.
     * @return Shared handle or null if already present.
     */
    [[nodiscard]] std::shared_ptr<Entry> CreateEntry(std::string_view key);

    /**
     * @brief Atomically obtains a live entry and reports its origin.
     * @param key Nonempty binary identifier.
     * @param created Optional output flag, true only for newly allocated entries.
     * @return Shared handle kept valid even after removal.
     */
    [[nodiscard]] std::shared_ptr<Entry> OpenOrCreate(
        std::string_view key,
        bool*            created = nullptr);

    /**
     * @brief Starts incremental traversal without refreshing the LRU order.
     * @return Cursor sharing the database lifetime.
     */
    [[nodiscard]] Iterator Iterate() const;

    /**
     * @brief Looks up the optional two-bit hint without opening a handle.
     * @param key Nonempty binary identifier.
     * @return Stored hint or zero when absent.
     */
    [[nodiscard]] std::uint8_t Hint(std::string_view key) const;

    /**
     * @brief Returns unused SQLite page memory to the allocator when idle.
     */
    void Idle();

    /**
     * @brief Samples active quota, operation counts and eviction totals.
     * @return Consistent directory-wide snapshot.
     */
    [[nodiscard]] Stats GetStats() const;

    /**
     * @brief Reports the maximum logical regular stream length for a key.
     * @param key Nonempty binary identifier.
     * @return Capacity less the key bytes, before charging sibling streams.
     */
    [[nodiscard]] std::int64_t MaxFileSize(std::string_view key) const;

    /**
     * @brief Runs backend work with a completion tied to public cache owners.
     * @param queue Owner-thread completion dispatcher.
     * @param work Owning callable accepting a Cache reference on the worker.
     * @param callback Owner-thread callable consuming the result future.
     * @param priority Larger values run first among queued tasks.
     * @details Releasing all public copies suppresses delivery. Entry jobs remain independent.
     */
    template <typename Work, typename Callback>
    void Post(IoQueue& queue, Work&& work, Callback&& callback, int priority = 0) const {
        /*
         * Keep the connection alive while avoiding an implicit public owner.
         * Recheck at dispatch because destruction can follow successful I/O.
         */
        std::weak_ptr<void> owner   = lifetime_;
        auto                backend = *this;
        backend.lifetime_.reset();
        auto result = queue.Submit(
            [owner, backend, task = std::forward<Work>(work)]() mutable {
                if (owner.expired()) {
                    throw std::system_error(std::make_error_code(std::errc::operation_canceled));
                }
                return task(backend);
            },
            priority);
        queue.Then(
            std::move(result),
            [owner, done = std::forward<Callback>(callback)](auto value) mutable {
                if (auto live = owner.lock()) {
                    done(std::move(value));
                }
            });
    }

private:

    /**
     * @brief Builds a private memory cache with an explicit quota.
     * @param capacity Logical byte budget.
     */
    explicit Cache(std::int64_t capacity);

    friend class Entry;
    friend class Iterator;

    /**
     * @brief Resolves or creates a generation while holding the writer lock.
     * @param key Nonempty binary identifier.
     * @param allowOpen Accept an existing entry.
     * @param allowCreate Allocate a missing entry.
     * @param created Optional output flag for a new generation.
     * @param expected Required row during iteration, zero for direct lookup.
     * @return Pinned generation or null on policy mismatch.
     */
    std::shared_ptr<Entry> Acquire(
        std::string_view key,
        bool             allowOpen,
        bool             allowCreate,
        bool*            created,
        std::int64_t     expected = 0);

    /**
     * @brief Shared connection and active generation registry.
     */
    std::shared_ptr<Detail::Database> state_;

    /**
     * @brief Public backend lifetime independent of open entry references.
     */
    std::shared_ptr<void> lifetime_ = std::make_shared<bool>(true);

    /**
     * @brief Physical row for an entry's private view, zero for key lookup.
     */
    std::int64_t id_ = 0;

    /**
     * @brief Cancellation token borrowed only by the worker's private view.
     */
    const std::atomic<bool>* cancel_ = nullptr;

    /**
     * @brief Rejects cancelled sparse work before publishing the transaction.
     * @throws std::system_error On cooperative cancellation.
     */
    void CheckCancelled() const;

    /**
     * @brief Checks for in-flight sparse work before a direct key operation.
     * @param key Binary identifier.
     * @param owner Retains the live handle until the connection unlocks.
     * @return Reservation for the duration of the call, or null when no handle exists.
     * @throws std::logic_error When another sparse operation is outstanding.
     */
    std::shared_ptr<std::atomic<bool>> ReserveSparse(
        std::string_view        key,
        std::shared_ptr<Entry>& owner) const;
};

}

#endif
