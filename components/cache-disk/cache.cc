/**
 * @file cache.cc
 * @brief Transactional chunk storage with persistent LRU ordering.
 */

#include "cache.h"

#include "database.h"
#include "entry.h"
#include "iterator.h"
#include "transaction.h"

#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace XOS::CacheDisk {
namespace {

using Detail::Statement;
using Detail::Transaction;

/**
 * @brief Maximum extent length bounds the backward search for overlapping data.
 */
constexpr std::int64_t kChunk = 32768;

/**
 * @brief Internal stream reserved for sparse extents.
 */
constexpr int kSparse = 3;

/**
 * @brief Checks binary identifiers and signed byte windows before arithmetic.
 * @param key Borrowed entry identifier.
 * @param offset First requested byte.
 * @param length Number of requested bytes.
 * @throws std::invalid_argument On empty keys or unrepresentable ranges.
 */
void Validate(std::string_view key, std::int64_t offset = 0, std::int64_t length = 0) {
    if (key.empty() || offset < 0 || length < 0 || offset > INT64_MAX - length) {
        throw std::invalid_argument("Invalid cache key or byte range");
    }
}

/**
 * @brief Protects the internal sparse stream from regular operations.
 * @param stream Public stream index.
 * @throws std::invalid_argument If the stream is outside the regular set.
 */
void CheckStream(int stream) {
    if (stream < 0 || stream >= kSparse) {
        throw std::invalid_argument("Invalid cache stream");
    }
}

/**
 * @brief Reads a required integer from the current transaction.
 * @param db Locked connection.
 * @param sql Scalar query.
 * @return First result value.
 * @throws std::runtime_error If accounting is unavailable.
 */
std::int64_t Scalar(sqlite3* db, const char* sql) {
    Statement query(db, sql);
    if (!query.Next()) {
        throw std::runtime_error("Missing cache accounting");
    }
    return query.Number();
}

/**
 * @brief Removes the oldest whole entries until the shared budget is met.
 * @param db Locked connection with an active transaction.
 */
void Evict(sqlite3* db) {
    /*
     * Delete triggers maintain the total even for explicit and time-based removals.
     */
    while (Scalar(db, "SELECT used>budget FROM limits_cache")) {
        Statement(
            db,
            "UPDATE entries SET key=id,cost=0 WHERE id=(SELECT id FROM entries WHERE "
            "typeof(key)='blob' ORDER BY rank LIMIT 1)")
            .Next();
        if (!sqlite3_changes(db)) {
            throw std::runtime_error("Inconsistent cache size");
        }
        Statement(db, "UPDATE activity SET evictions=evictions+1").Next();
    }
}

/**
 * @brief Assigns a distinct LRU rank even if the system clock moves backward.
 * @param db Locked connection.
 * @param id Existing entry row.
 */
void Refresh(sqlite3* db, std::int64_t id) {
    const auto now = std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    Statement(
        db,
        "UPDATE entries SET stamp=?1,rank=(SELECT max(rank) FROM entries)+1 WHERE id=?2",
        now,
        id)
        .Next();
}

/**
 * @brief Computes a per-extent checksum for detecting damaged payloads.
 * @param bytes Stored binary data.
 * @return Unsigned FNV-1a value.
 */
std::uint32_t Checksum(std::string_view bytes) {
    std::uint32_t hash = 2166136261u;
    for (unsigned char byte : bytes) {
        hash = (hash ^ byte) * 16777619u;
    }
    return hash;
}

/**
 * @brief Checks payload integrity before copying or retaining a fragment.
 * @param row Cursor positioned on offset, payload and checksum.
 * @return Borrowed data valid through the current row.
 * @throws std::runtime_error On malformed or damaged data.
 */
std::string_view CheckedBytes(const Statement& row) {
    const auto data = row.Bytes(1);
    if (data.size() > kChunk || Checksum(data) != row.Number(2) || row.Number() < 0 ||
        row.Number() > INT64_MAX - static_cast<std::int64_t>(data.size())) {
        throw std::runtime_error("Corrupt cache chunk");
    }
    return data;
}

/**
 * @brief Stops a chunk loop before touching more pages after cancellation.
 * @param cancel Optional token borrowed during a single sparse operation.
 * @throws std::system_error When the operation is cancelled.
 */
void CheckToken(const std::atomic<bool>* cancel) {
    if (cancel && cancel->load()) {
        throw std::system_error(std::make_error_code(std::errc::operation_canceled));
    }
}

/**
 * @brief Inserts nonoverlapping bytes in bounded chunks.
 * @param db Locked connection.
 * @param id Owning entry.
 * @param stream Internal stream index.
 * @param offset First stored byte.
 * @param data Borrowed source bytes.
 * @param cancel Optional cooperative cancellation flag.
 */
void Insert(
    sqlite3*                 db,
    std::int64_t             id,
    int                      stream,
    std::int64_t             offset,
    std::string_view         data,
    const std::atomic<bool>* cancel) {
    while (!data.empty()) {
        CheckToken(cancel);
        const auto part = data.substr(0, kChunk);
        Statement(
            db,
            "INSERT INTO chunks VALUES(?1,?2,?3,?4,?5)",
            id,
            stream,
            offset,
            part,
            Checksum(part))
            .Next();
        offset += static_cast<std::int64_t>(part.size());
        data.remove_prefix(part.size());
    }
}

/**
 * @brief Replaces overlapping extents while preserving both boundary fragments.
 * @param db Locked connection.
 * @param id Owning entry.
 * @param stream Internal stream index.
 * @param offset First replacement byte.
 * @param data Borrowed replacement.
 * @param truncate Remove all subsequent extents when true.
 * @param cancel Optional cooperative cancellation flag.
 * @return Net change in stored payload bytes.
 */
std::int64_t Replace(
    sqlite3*                 db,
    std::int64_t             id,
    int                      stream,
    std::int64_t             offset,
    std::string_view         data,
    bool                     truncate,
    const std::atomic<bool>* cancel) {
    const auto   end   = offset + static_cast<std::int64_t>(data.size());
    const auto   limit = truncate ? INT64_MAX : end;
    const auto   lower = offset - kChunk;
    std::int64_t delta = data.size();

    /*
     * Fetch only boundary payloads. A full replacement must be able to repair
     * corrupt data without reading the chunks that will be discarded.
     * Include short adjacent chunks to coalesce sequential small writes.
     */
    std::string prefix;
    std::string suffix;
    {
        Statement rows(
            db,
            "SELECT pos,data,hash FROM chunks WHERE owner=?1 AND stream=?2 "
            "AND pos>?3 AND pos<=?4 AND pos+length(data)>=?5 "
            "AND (pos<?5 OR pos+length(data)>?4)",
            id,
            stream,
            lower,
            limit,
            offset);
        while (rows.Next()) {
            const auto start = rows.Number();
            const auto bytes = CheckedBytes(rows);
            const auto stop  = start + static_cast<std::int64_t>(bytes.size());
            if (start < offset) {
                prefix = bytes.substr(0, offset - start);
            }
            if (stop > limit) {
                suffix = bytes.substr(limit - start);
            }
        }
    }

    /*
     * Sparse charges exclude holes. Regular streams use their logical sizes.
     */
    if (stream == kSparse) {
        Statement overlap(
            db,
            "SELECT sum(min(pos+length(data),?4)-max(pos,?5)) FROM chunks "
            "WHERE owner=?1 AND stream=?2 AND pos>?3 AND pos<?4 AND pos+length(data)>?5",
            id,
            stream,
            lower,
            limit,
            offset);
        overlap.Next();
        delta -= overlap.Number();
    }
    Statement(
        db,
        "DELETE FROM chunks WHERE owner=?1 AND stream=?2 AND pos>?3 "
        "AND pos<=?4 AND pos+length(data)>=?5",
        id,
        stream,
        lower,
        limit,
        offset)
        .Next();

    /*
     * Bound temporary storage to the edge chunks even for large replacements.
     */
    const auto start = offset - static_cast<std::int64_t>(prefix.size());
    if (data.size() < kChunk) {
        prefix.append(data);
        prefix.append(suffix);
        Insert(db, id, stream, start, prefix, cancel);
    } else {
        Insert(db, id, stream, start, prefix, cancel);
        Insert(db, id, stream, offset, data, cancel);
        Insert(db, id, stream, end, suffix, cancel);
    }
    return delta;
}

/**
 * @brief Keeps control stream zero neutral until a payload format is chosen.
 * @param db Locked connection.
 * @param id Physical entry.
 * @param stream Validated internal stream.
 * @param writing Persist the selected format on the first write.
 * @throws std::logic_error If sparse and regular payloads would be mixed.
 */
void CheckMode(sqlite3* db, std::int64_t id, int stream, bool writing) {
    if (!stream) {
        return;
    }
    const int mode = stream == kSparse ? 2 : 1;
    Statement format(db, "SELECT mode FROM attributes WHERE owner=?1", id);
    if (!format.Next()) {
        throw std::runtime_error("Missing cache mode");
    }
    if (format.Number() != 0 && format.Number() != mode) {
        throw std::logic_error("Incompatible sparse and regular streams");
    }
    if (writing && !format.Number()) {
        Statement(db, "UPDATE attributes SET mode=?1 WHERE owner=?2", mode, id).Next();
    }
}

/**
 * @brief Updates stream lengths and charges payload before publishing an entry.
 * @param db Connection inside a write transaction.
 * @param key Binary identifier.
 * @param offset First replacement byte.
 * @param data Borrowed replacement.
 * @param stream Validated stream index.
 * @param truncate Discard subsequent bytes when true.
 * @param generation Pinned row or zero for direct key access.
 * @param cancel Optional cooperative cancellation flag.
 * @throws std::length_error If the entry alone exceeds the budget.
 */
void Store(
    sqlite3*                 db,
    std::string_view         key,
    std::int64_t             offset,
    std::string_view         data,
    int                      stream,
    bool                     truncate,
    std::int64_t             generation = 0,
    const std::atomic<bool>* cancel     = nullptr) {
    Validate(key, offset, data.size());
    const auto budget = Scalar(db, "SELECT budget FROM limits_cache");
    const auto length = static_cast<std::int64_t>(data.size());
    if (length > budget || (stream != kSparse && offset + length > budget)) {
        throw std::length_error("Cache stream exceeds capacity");
    }
    if (!generation) {
        Statement(
            db,
            "INSERT INTO entries(key,cost) VALUES(?1,length(?1)) ON CONFLICT(key) DO NOTHING",
            key)
            .Next();
    }

    /*
     * Fetch all stream lengths together so a write can preserve sibling sizes.
     */
    Statement entry(
        db,
        "SELECT id,cost,a,b,c,typeof(key)='integer' FROM entries WHERE "
        "id=coalesce(nullif(?2,0),(SELECT id FROM entries WHERE key=?1))",
        key,
        generation);
    if (!entry.Next()) {
        throw std::runtime_error("Missing cache entry");
    }
    const auto id       = entry.Number();
    const bool detached = entry.Number(5) != 0;
    Statement(db, "INSERT OR IGNORE INTO attributes(owner) VALUES(?1)", id).Next();
    CheckMode(db, id, stream, true);
    auto cost = entry.Number(1);
    if (detached) {
        Statement stored(
            db, "SELECT coalesce(sum(length(data)),0) FROM chunks WHERE owner=?1 AND stream=3", id);
        stored.Next();
        cost = static_cast<std::int64_t>(key.size()) + entry.Number(2) + entry.Number(3) +
               entry.Number(4) + stored.Number();
    }
    std::int64_t sizes[] = {entry.Number(2), entry.Number(3), entry.Number(4)};
    auto         delta   = Replace(db, id, stream, offset, data, truncate, cancel);
    if (stream != kSparse) {
        const auto previous = sizes[stream];
        sizes[stream]       = truncate ? offset + length : std::max(previous, offset + length);
        delta               = sizes[stream] - previous;
    }
    if (delta > budget - cost) {
        throw std::length_error("Cache entry exceeds capacity");
    }
    Statement(
        db,
        "UPDATE entries SET cost=?1,a=?2,b=?3,c=?4 WHERE id=?5",
        detached ? 0 : cost + delta,
        sizes[0],
        sizes[1],
        sizes[2],
        id)
        .Next();
    Refresh(db, id);
    Evict(db);
}

/**
 * @brief Reads intersecting chunks, synthesizing gaps only for regular streams.
 * @param db Locked connection inside a transaction.
 * @param key Binary identifier.
 * @param offset First requested byte.
 * @param length Requested byte count.
 * @param stream Validated stream index.
 * @param generation Pinned row or zero for key lookup.
 * @param cancel Optional cooperative cancellation flag.
 * @return Owned data or nullopt for a miss.
 */
std::optional<std::string> Load(
    sqlite3*                 db,
    std::string_view         key,
    std::int64_t             offset,
    std::int64_t             length,
    int                      stream,
    std::int64_t             generation,
    const std::atomic<bool>* cancel = nullptr) {
    Validate(key, offset, length);
    Statement entry(
        db,
        "SELECT id,a,b,c FROM entries WHERE id=coalesce(nullif(?2,0),(SELECT id FROM entries WHERE "
        "key=?1))",
        key,
        generation);
    if (!entry.Next()) {
        return std::nullopt;
    }
    const auto id = entry.Number();
    CheckMode(db, id, stream, false);
    const auto sparse = stream == kSparse;
    const auto end = sparse ? offset + length : std::min(offset + length, entry.Number(stream + 1));
    std::string result;
    if (!sparse && end > offset) {
        result.resize(end - offset);
    }

    /*
     * An extent starting at most one chunk earlier may cover the requested byte.
     */
    Statement rows(
        db,
        "SELECT pos,data,hash FROM chunks WHERE owner=?1 AND stream=?2 "
        "AND pos>?3 AND pos<?4 AND pos+length(data)>?5 ORDER BY pos",
        id,
        stream,
        offset - kChunk,
        end,
        offset);
    while (end > offset && rows.Next()) {
        CheckToken(cancel);
        const auto start = rows.Number();
        const auto first = std::max(start, offset);
        if (sparse && first - offset != static_cast<std::int64_t>(result.size())) {
            break;
        }
        const auto part = CheckedBytes(rows).substr(first - start, end - first);
        if (sparse) {
            result.append(part);
        } else {
            result.replace(first - offset, part.size(), part);
        }
    }
    Refresh(db, id);
    return result;
}

}

/**
 * @brief Constructs a volatile cache with no filesystem ownership.
 * @param capacity Logical byte budget.
 */
Cache::Cache(std::int64_t capacity) : state_(Detail::Database::Memory()) {
    Resize(capacity ? capacity : 32LL << 20);
}

/**
 * @brief Creates an independent memory backend.
 * @param capacity Logical byte budget.
 * @return New volatile cache.
 */
Cache Cache::Memory(std::int64_t capacity) {
    return Cache(capacity);
}

/**
 * @brief Opens the directory and applies the requested quota.
 * @param directory Writable local cache directory.
 * @param capacity Logical byte budget, zero selects an automatic size.
 * @throws std::invalid_argument If the budget is negative.
 */
Cache::Cache(const std::filesystem::path& directory, std::int64_t capacity) {
    if (capacity < 0) {
        throw std::invalid_argument("Negative cache capacity");
    }
    state_ = Detail::Database::Open(directory);
    if (!capacity) {
        const auto space = std::filesystem::space(directory);
        capacity         = std::clamp<std::uintmax_t>(space.available / 10, 1ULL << 20, 1ULL << 30);
    }
    Resize(capacity);
}

/**
 * @brief Replaces one complete stream and preserves the others.
 * @param key Nonempty binary identifier.
 * @param data Replacement bytes, possibly empty.
 * @param stream Regular stream index from zero to two.
 */
void Cache::Put(std::string_view key, std::string_view data, int stream) {
    Write(key, 0, data, stream, true);
}

/**
 * @brief Reads a whole regular stream and refreshes recency.
 * @param key Nonempty binary identifier.
 * @param stream Regular stream index from zero to two.
 * @return Owned bytes, possibly empty, or nullopt for a missing key.
 */
std::optional<std::string> Cache::Get(std::string_view key, int stream) {
    return Read(key, 0, INT64_MAX, stream);
}

/**
 * @brief Writes a regular stream, filling gaps with logical zero bytes.
 * @param key Nonempty binary identifier, created on demand.
 * @param offset Nonnegative starting byte.
 * @param data Replacement bytes.
 * @param stream Regular stream index from zero to two.
 * @param truncate Discard any suffix after the replacement.
 */
void Cache::Write(
    std::string_view key,
    std::int64_t     offset,
    std::string_view data,
    int              stream,
    bool             truncate) {
    CheckStream(stream);
    Transaction transaction(state_->mutex_, state_->db_);
    Store(state_->db_, key, offset, data, stream, truncate, id_);
    transaction.Commit();
    ++state_->activity_.writes_;
}

/**
 * @brief Adds or overwrites sparse bytes without charging gaps.
 * @param key Nonempty binary identifier.
 * @param offset Nonnegative starting byte.
 * @param data Nonempty replacement bytes.
 */
void Cache::WriteSparse(std::string_view key, std::int64_t offset, std::string_view data) {
    if (data.empty()) {
        throw std::invalid_argument("Empty sparse write");
    }
    /*
     * Keep the handle alive beyond the connection lock. Final release needs
     * the same mutex to reclaim a detached generation.
     */
    std::shared_ptr<Entry>             owner;
    std::shared_ptr<std::atomic<bool>> reservation;
    Transaction                        transaction(state_->mutex_, state_->db_);
    reservation        = ReserveSparse(key, owner);
    const auto* cancel = reservation ? reservation.get() : cancel_;

    CheckToken(cancel);
    Store(state_->db_, key, offset, data, kSparse, false, id_, cancel);
    CheckToken(cancel);
    transaction.Commit();
    ++state_->activity_.writes_;
}

/**
 * @brief Reads up to the regular stream end.
 * @param key Nonempty binary identifier.
 * @param offset Nonnegative starting byte.
 * @param length Maximum byte count.
 * @param stream Regular stream index from zero to two.
 * @return Owned bytes, empty at EOF, or nullopt for a missing key.
 */
std::optional<std::string>
Cache::Read(std::string_view key, std::int64_t offset, std::int64_t length, int stream) {
    CheckStream(stream);
    Transaction transaction(state_->mutex_, state_->db_);
    auto        result = Load(state_->db_, key, offset, length, stream, id_);
    transaction.Commit();
    if (result) {
        ++state_->activity_.hits_;
    } else {
        ++state_->activity_.misses_;
    }
    return result;
}

/**
 * @brief Reads only consecutive sparse bytes beginning at the offset.
 * @param key Nonempty binary identifier.
 * @param offset Nonnegative starting byte.
 * @param length Maximum byte count.
 * @return Owned bytes, empty at a hole, or nullopt for a missing key.
 */
std::optional<std::string>
Cache::ReadSparse(std::string_view key, std::int64_t offset, std::int64_t length) {
    /*
     * Keep the handle alive beyond the connection lock. Final release needs
     * the same mutex to reclaim a detached generation.
     */
    std::shared_ptr<Entry>             owner;
    std::shared_ptr<std::atomic<bool>> reservation;
    Transaction                        transaction(state_->mutex_, state_->db_);
    reservation        = ReserveSparse(key, owner);
    const auto* cancel = reservation ? reservation.get() : cancel_;

    CheckToken(cancel);
    auto result = Load(state_->db_, key, offset, length, kSparse, id_, cancel);
    CheckToken(cancel);
    transaction.Commit();
    if (result) {
        ++state_->activity_.hits_;
    } else {
        ++state_->activity_.misses_;
    }
    return result;
}

/**
 * @brief Locates the first contiguous sparse run in a window.
 * @param key Nonempty binary identifier.
 * @param offset Nonnegative window start.
 * @param length Window size in bytes.
 * @return Clipped range or nullopt when no bytes are present.
 */
std::optional<Cache::Range>
Cache::Available(std::string_view key, std::int64_t offset, std::int64_t length) {
    Validate(key, offset, length);
    /*
     * Keep the handle alive beyond the connection lock. Final release needs
     * the same mutex to reclaim a detached generation.
     */
    std::shared_ptr<Entry>             owner;
    std::shared_ptr<std::atomic<bool>> reservation;
    std::lock_guard                    lock(state_->mutex_);
    reservation        = ReserveSparse(key, owner);
    const auto* cancel = reservation ? reservation.get() : cancel_;

    CheckToken(cancel);
    Statement entry(
        state_->db_,
        "SELECT id FROM entries WHERE id=coalesce(nullif(?2,0),(SELECT id FROM entries WHERE "
        "key=?1))",
        key,
        id_);
    if (!entry.Next()) {
        return std::nullopt;
    }
    CheckMode(state_->db_, entry.Number(), kSparse, false);
    Statement rows(
        state_->db_,
        "SELECT pos,length(data) FROM chunks WHERE owner=?1 "
        "AND stream=?2 AND pos>?3 AND pos<?4 AND pos+length(data)>?5 ORDER BY pos",
        entry.Number(),
        kSparse,
        offset - kChunk,
        offset + length,
        offset);

    /*
     * Stop at the first gap following a hit, even if later chunks fit the window.
     */
    std::optional<Range> result;
    while (length && rows.Next()) {
        CheckToken(cancel);
        if (rows.Number() < 0 || rows.Number(1) <= 0 || rows.Number(1) > kChunk ||
            rows.Number() > INT64_MAX - rows.Number(1)) {
            throw std::runtime_error("Corrupt sparse extent");
        }
        const auto start = std::max(offset, rows.Number());
        const auto stop  = std::min(offset + length, rows.Number() + rows.Number(1));
        if (!result) {
            result.emplace(start, 0);
        }
        if (start != result->first + result->second) {
            break;
        }
        result->second += stop - start;
    }
    CheckToken(cancel);
    return result;
}

/**
 * @brief Deletes all streams for a key.
 * @param key Nonempty binary identifier.
 * @return True if the entry existed.
 */
bool Cache::Remove(std::string_view key) {
    Validate(key);
    std::lock_guard lock(state_->mutex_);
    Statement(state_->db_, "UPDATE entries SET key=id,cost=0 WHERE key=?1", key).Next();
    return sqlite3_changes(state_->db_) != 0;
}

/**
 * @brief Lists entries from most to least recently used without touching them.
 * @return Owned snapshot of binary keys.
 */
std::vector<std::string> Cache::Keys() const {
    std::lock_guard lock(state_->mutex_);
    Statement       rows(
        state_->db_, "SELECT key FROM entries WHERE typeof(key)='blob' ORDER BY rank DESC");
    std::vector<std::string> keys;
    while (rows.Next()) {
        keys.emplace_back(rows.Bytes(0));
    }
    return keys;
}

/**
 * @brief Measures logical bytes by last access time.
 * @param begin Inclusive Unix microseconds.
 * @param end Exclusive Unix microseconds.
 * @return Total key, regular stream and stored sparse bytes.
 */
std::int64_t Cache::Size(std::int64_t begin, std::int64_t end) const {
    std::lock_guard lock(state_->mutex_);
    if (begin == INT64_MIN && end == INT64_MAX) {
        return Scalar(state_->db_, "SELECT used FROM limits_cache");
    }
    Statement query(
        state_->db_, "SELECT sum(cost) FROM entries WHERE stamp>=?1 AND stamp<?2", begin, end);
    query.Next();
    return query.Number();
}

/**
 * @brief Deletes entries by last access time.
 * @param begin Inclusive Unix microseconds.
 * @param end Exclusive Unix microseconds.
 */
void Cache::Clear(std::int64_t begin, std::int64_t end) {
    std::lock_guard lock(state_->mutex_);
    Statement(
        state_->db_,
        "UPDATE entries SET key=id,cost=0 WHERE typeof(key)='blob' AND stamp>=?1 AND stamp<?2",
        begin,
        end)
        .Next();
}

/**
 * @brief Changes the shared budget and immediately evicts oldest entries.
 * @param capacity Positive logical byte limit including keys.
 */
void Cache::Resize(std::int64_t capacity) {
    if (capacity < 0) {
        throw std::invalid_argument("Invalid cache capacity");
    }
    Transaction transaction(state_->mutex_, state_->db_);
    Statement(state_->db_, "UPDATE limits_cache SET budget=?1", std::max<std::int64_t>(1, capacity))
        .Next();
    Evict(state_->db_);
    transaction.Commit();
}

/**
 * @brief Looks up lengths and recency without loading data or refreshing the entry.
 * @param key Nonempty binary identifier.
 * @return Metadata snapshot or nullopt for a missing key.
 */
std::optional<EntryInfo> Cache::Inspect(std::string_view key) const {
    Validate(key);
    std::lock_guard lock(state_->mutex_);
    Statement       row(
        state_->db_,
        "SELECT a,b,c,CASE WHEN typeof(key)='integer' THEN (SELECT coalesce(sum(length(data)),0) "
        "FROM chunks WHERE owner=entries.id AND stream=3) ELSE cost-length(key)-a-b-c END,stamp "
        "FROM entries WHERE id=coalesce(nullif(?2,0),(SELECT id FROM entries WHERE key=?1))",
        key,
        id_);
    if (!row.Next()) {
        return std::nullopt;
    }
    return EntryInfo{
        {row.Number(), row.Number(1), row.Number(2)},
        row.Number(3), row.Number(4)
    };
}

/**
 * @brief Refreshes recency after an external cache hit.
 * @param key Nonempty binary identifier.
 * @return False when the key is missing.
 */
bool Cache::Touch(std::string_view key) {
    Validate(key);
    Transaction transaction(state_->mutex_, state_->db_);
    Statement   row(state_->db_, "SELECT id FROM entries WHERE key=?1", key);
    if (!row.Next()) {
        return false;
    }
    Refresh(state_->db_, row.Number());
    transaction.Commit();
    return true;
}

/**
 * @brief Creates an empty entry only if the key is absent.
 * @param key Nonempty binary identifier.
 * @return True on creation, false when already present.
 * @throws std::length_error If the key exceeds capacity.
 */
bool Cache::Create(std::string_view key) {
    Validate(key);
    Transaction transaction(state_->mutex_, state_->db_);
    Statement   row(state_->db_, "SELECT id FROM entries WHERE key=?1", key);
    if (row.Next()) {
        return false;
    }
    Store(state_->db_, key, 0, {}, 0, true);
    transaction.Commit();
    return true;
}

/**
 * @brief Counts all keys without materializing them.
 * @return Number of resident entries.
 */
std::int64_t Cache::Count() const {
    std::lock_guard lock(state_->mutex_);
    return Scalar(state_->db_, "SELECT count(*) FROM entries WHERE typeof(key)='blob'");
}

/**
 * @brief Reads the current shared cache budget.
 * @return Logical capacity in bytes.
 */
std::int64_t Cache::Capacity() const {
    std::lock_guard lock(state_->mutex_);
    return Scalar(state_->db_, "SELECT budget FROM limits_cache");
}

/**
 * @brief Shares sparse exclusion between key calls and pinned handles.
 * @param key Binary identifier.
 * @param owner Outlives the database guard if a matching generation exists.
 * @return Token for a direct call through an existing handle.
 */
std::shared_ptr<std::atomic<bool>> Cache::ReserveSparse(
    std::string_view        key,
    std::shared_ptr<Entry>& owner) const {
    if (id_) {
        return {};
    }
    Validate(key);
    Statement row(state_->db_, "SELECT id FROM entries WHERE key=?1", key);
    if (row.Next()) {
        const auto slot = state_->handles_.find(row.Number());
        if (slot != state_->handles_.end()) {
            owner = slot->second.lock();
            if (owner) {
                return owner->Reserve();
            }
        }
    }
    return {};
}

/**
 * @brief Checks for cancellation before exposing any sparse changes.
 * @throws std::system_error If cancellation won the race with publication.
 */
void Cache::CheckCancelled() const {
    CheckToken(cancel_);
}

/**
 * @brief Resolves an entry and pins its physical row in the same transaction.
 * @param key Binary identifier.
 * @param allowOpen Accept existing keys.
 * @param allowCreate Create missing keys.
 * @param created Optional output indicating creation.
 * @param expected Required iterator row, zero for direct lookup.
 * @return Handle or null for an incompatible lookup.
 */
std::shared_ptr<Entry> Cache::Acquire(
    std::string_view key,
    bool             allowOpen,
    bool             allowCreate,
    bool*            created,
    std::int64_t     expected) {
    Validate(key);

    /*
     * Declare the result before taking the lock. On rollback a final shared
     * reference must be destroyed only after the transaction has unlocked.
     */
    std::shared_ptr<Entry> result;
    Transaction            transaction(state_->mutex_, state_->db_);
    auto*                  db = state_->db_;
    Statement              row(db, "SELECT id FROM entries WHERE key=?1", key);
    const bool             found = row.Next();
    if ((found && !allowOpen) || (!found && !allowCreate)) {
        return {};
    }
    if (!found) {
        Store(db, key, 0, {}, 0, true);
    }
    Statement current(db, "SELECT id FROM entries WHERE key=?1", key);
    if (!current.Next() || (expected && current.Number() != expected)) {
        return {};
    }
    const auto id = current.Number();
    if (found && !expected) {
        Refresh(db, id);
    }
    auto& slot = state_->handles_[id];
    result     = slot.lock();
    if (!result) {
        result.reset(new Entry(*this, key));
        Statement(db, "INSERT OR IGNORE INTO pins VALUES(?1)", id).Next();
    }
    transaction.Commit();
    if (!result->view_.id_) {
        result->view_.id_ = id;
    }
    slot = result;
    if (created) {
        *created = !found;
    }
    return result;
}

/**
 * @brief Opens an existing generation.
 * @param key Binary identifier.
 * @return Shared entry or null on a miss.
 */
std::shared_ptr<Entry> Cache::Open(std::string_view key) {
    return Acquire(key, true, false, nullptr);
}

/**
 * @brief Attempts exclusive creation.
 * @param key Binary identifier.
 * @return Shared entry or null on collision.
 */
std::shared_ptr<Entry> Cache::CreateEntry(std::string_view key) {
    return Acquire(key, false, true, nullptr);
}

/**
 * @brief Resolves a key atomically, allocating on a miss.
 * @param key Binary identifier.
 * @param created Optional output for newly allocated entries.
 * @return Shared entry generation.
 */
std::shared_ptr<Entry> Cache::OpenOrCreate(std::string_view key, bool* created) {
    return Acquire(key, true, true, created);
}

/**
 * @brief Starts a cursor over currently visible rows.
 * @return Independently owned cursor.
 */
Iterator Cache::Iterate() const {
    return Iterator(*this);
}

/**
 * @brief Reads an index hint without updating recency.
 * @param key Nonempty binary identifier.
 * @return Two hint bits or zero on a miss.
 */
std::uint8_t Cache::Hint(std::string_view key) const {
    Validate(key);
    std::lock_guard lock(state_->mutex_);
    Statement       row(state_->db_, "SELECT hint FROM hints WHERE key=?1", key);
    return row.Next() ? static_cast<std::uint8_t>(row.Number()) : 0;
}

/**
 * @brief Releases cached SQLite pages after a burst of disk activity.
 */
void Cache::Idle() {
    std::lock_guard lock(state_->mutex_);
    sqlite3_db_release_memory(state_->db_);
}

/**
 * @brief Reads counters under the same lock as the shared quota.
 * @return Consistent activity and occupancy.
 */
Stats Cache::GetStats() const {
    std::lock_guard lock(state_->mutex_);
    auto            stats = state_->activity_;
    stats.entries_   = Scalar(state_->db_, "SELECT count(*) FROM entries WHERE typeof(key)='blob'");
    stats.bytes_     = Scalar(state_->db_, "SELECT used FROM limits_cache");
    stats.capacity_  = Scalar(state_->db_, "SELECT budget FROM limits_cache");
    stats.evictions_ = Scalar(state_->db_, "SELECT evictions FROM activity");
    return stats;
}

/**
 * @brief Computes the largest regular stream when other streams are empty.
 * @param key Binary identifier.
 * @return Available bytes after charging the key.
 */
std::int64_t Cache::MaxFileSize(std::string_view key) const {
    Validate(key);
    return std::max<std::int64_t>(0, Capacity() - static_cast<std::int64_t>(key.size()));
}

}
