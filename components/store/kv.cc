/**
 * @file kv.cc
 * @brief Implements persistent string storage using LevelDB.
 */

#include "kv.h"
#include "kv-env.h"
#include "../../common/functional/scope-exit.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <vector>

#include <leveldb/db.h>
#include <leveldb/write_batch.h>

namespace XOS {

namespace {

/**
 * @brief Table block threshold used to leave room for already buffered entries.
 */
constexpr std::size_t kTableBlockSize = 4096;

/**
 * @brief Space for the internal key tag, three length fields, and restart metadata.
 */
constexpr std::size_t kTableEntryOverhead = 8 + 3 * 5 + 2 * sizeof(std::uint32_t);

/**
 * @brief Largest table block representable by LevelDB's offsets and native pointer arithmetic.
 */
constexpr std::size_t kMaxBlockSize = std::min<std::size_t>(
    std::numeric_limits<std::uint32_t>::max(),
    std::numeric_limits<std::ptrdiff_t>::max());

/**
 * @brief Largest combined key and value payload after reserving space for block overhead.
 */
constexpr std::size_t kMaxEntryPayload = kMaxBlockSize - kTableBlockSize - kTableEntryOverhead;

/**
 * @brief Tracks directories being opened or held by LocalStore instances in this process.
 */
struct OpenDirectories {
    /**
     * @brief Serializes checks and changes to the directory registrations.
     */
    std::mutex mutex_;

    /**
     * @brief Borrows canonical paths from instances until their handles have closed.
     */
    std::vector<const std::filesystem::path*> paths_;
};

/**
 * @brief Access the registry shared by LocalStore instances in this process.
 * @return The registry used for opening and closing databases.
 */
OpenDirectories& GetOpenDirectories() {
    // Initialize lazily so a statically constructed store can register its path.
    static OpenDirectories directories;
    return directories;
}

/**
 * @brief Reserve a directory before calling LevelDB's open routine.
 * @param directory Canonical path owned by the instance until it releases the reservation.
 * @throws std::runtime_error If a LocalStore already holds the directory in this process.
 */
void ReserveDirectory(const std::filesystem::path& directory) {
    // LevelDB 1.23 may close a second descriptor for an already locked file on POSIX. Closing it
    // releases the process's existing file lock, so reject duplicate opens before entering it.
    auto&                 directories = GetOpenDirectories();
    const std::lock_guard lock(directories.mutex_);
    for (const auto* openDirectory : directories.paths_) {
        // Compare filesystem identity as well as spelling on case-insensitive filesystems.
        std::error_code error;
        if (directory == *openDirectory ||
            std::filesystem::equivalent(directory, *openDirectory, error)) {
            throw std::runtime_error(
                "Local store is already open: " + Detail::StorePathName(directory));
        }
    }
    directories.paths_.push_back(&directory);
}

/**
 * @brief Release a reservation after a failed open or after closing the database handle.
 * @param directory The same path object originally registered by the instance.
 */
void ReleaseDirectory(const std::filesystem::path& directory) noexcept {
    // Match the registered object so cleanup no longer depends on the filesystem.
    auto&                 directories = GetOpenDirectories();
    const std::lock_guard lock(directories.mutex_);
    std::erase(directories.paths_, &directory);
}

/**
 * @brief Decide whether LevelDB may initialize the directory from scratch.
 * @param directory Canonical database directory to inspect.
 * @return True for a new or interrupted initial creation, false for an existing database.
 * @throws std::filesystem::filesystem_error If the directory cannot be inspected.
 * @throws std::runtime_error If an occupied directory has no manifest pointer.
 */
bool CanCreateDatabase(const std::filesystem::path& directory) {
    // CURRENT names the active manifest. An existing store must open with creation disabled.
    const auto current = directory / "CURRENT";
    if (std::filesystem::exists(current)) {
        return false;
    }

    // These are the only files LevelDB 1.23 can leave before installing its first CURRENT.
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const auto name = entry.path().filename();
        if ((name == "LOCK" || name == "LOG" || name == "LOG.old" || name == "MANIFEST-000001" ||
             name == "000001.dbtmp") &&
            entry.symlink_status().type() == std::filesystem::file_type::regular) {
            continue;
        }

        // Another process can finish initializing while this directory is being inspected.
        if (std::filesystem::exists(current)) {
            return false;
        }
        throw std::runtime_error(
            "Local store directory is not empty and has no CURRENT file: " +
            Detail::StorePathName(directory));
    }
    return true;
}

/**
 * @brief Configure reads to verify checksums on data read from disk.
 * @param fillCache Whether blocks read during this operation should populate the cache.
 * @return Options for a checksum-verified read.
 */
constexpr leveldb::ReadOptions CheckedRead(bool fillCache) {
    // Scans can bypass cache population so point reads retain their working set.
    leveldb::ReadOptions options;
    options.verify_checksums = true;
    options.fill_cache       = fillCache;
    return options;
}

/**
 * @brief Configure a write to sync its log record before returning.
 * @return Options for a synchronous LevelDB write.
 */
constexpr leveldb::WriteOptions SynchronousWrite() {
    // LevelDB defaults to buffered writes.
    leveldb::WriteOptions options;
    options.sync = true;
    return options;
}

/**
 * @brief Reject an entry before LevelDB narrows lengths or encodes its internal key.
 * @param keySize Number of user key bytes.
 * @param valueSize Number of value bytes, zero for operations that take a key alone.
 * @throws std::length_error If the payload exceeds the encoding limit.
 */
void CheckEntrySize(std::size_t keySize, std::size_t valueSize = 0) {
    // Subtract after checking the key size so arithmetic itself cannot overflow.
    if (keySize > kMaxEntryPayload || valueSize > kMaxEntryPayload - keySize) {
        throw std::length_error("Local store entry exceeds the LevelDB encoding limit");
    }
}

/**
 * @brief Borrow string bytes in a form accepted by LevelDB.
 * @param bytes Source bytes, which must outlive the returned slice.
 * @return A view over the same bytes, with valid backing storage for an empty input.
 */
leveldb::Slice ToSlice(std::string_view bytes) noexcept {
    return {bytes.empty() ? "" : bytes.data(), bytes.size()};
}

/**
 * @brief Turn a LevelDB failure into a C++ exception with its error detail.
 * @param status Result of the LevelDB operation.
 * @param operation Description of the operation for the error message.
 * @throws std::runtime_error If the status reports a failure.
 */
void CheckStatus(const leveldb::Status& status, std::string_view operation) {
    // Keep the database diagnostic so callers can distinguish I/O and locking errors.
    if (!status.ok()) {
        throw std::runtime_error(std::string(operation) + ": " + status.ToString());
    }
}

}  // namespace

/**
 * @brief Open an existing LevelDB database or create one at the given directory.
 * @param dataPath Dedicated database directory, absolute or relative to the working directory.
 * @throws std::invalid_argument If the path is empty or contains a null byte.
 * @throws std::filesystem::filesystem_error If the directory cannot be prepared.
 * @throws std::runtime_error If the directory is already open, contains existing files without a
 *     manifest pointer, or cannot be opened by LevelDB.
 */
LocalStore::LocalStore(const std::filesystem::path& dataPath) {
    // Reject paths that could resolve to an unintended directory.
    const auto& nativePath = dataPath.native();
    if (nativePath.empty() || nativePath.find('\0') != nativePath.npos) {
        throw std::invalid_argument("Local store requires a nonempty directory without null bytes");
    }

    // Use one absolute name for directory aliases and for later background operations.
    const auto directory = std::filesystem::absolute(dataPath);
    std::filesystem::create_directories(directory);
    directory_ = std::filesystem::canonical(directory);

    // Release the registration if inspection or opening fails, so callers can retry.
    ReserveDirectory(directory_);
    XOS::Common::ScopeExit releaseOnFailure([this]() noexcept { ReleaseDirectory(directory_); });

    // Protect existing files from reinitialization and surface errors during recovery and reads.
    leveldb::Options options;
    options.env               = &Detail::GetLocalStoreEnv();
    options.create_if_missing = CanCreateDatabase(directory_);
    options.paranoid_checks   = true;
    options.block_size        = kTableBlockSize;

    // Keep new tables readable by older Store builds that shipped without Snappy support.
    options.compression = leveldb::kNoCompression;

    // LevelDB transfers ownership of this handle on success.
    leveldb::DB* database = nullptr;
    CheckStatus(
        leveldb::DB::Open(options, Detail::StorePathName(directory_), &database),
        "Open local store");
    db_.reset(database);
    releaseOnFailure.Release();
}

/**
 * @brief Release the database handle and directory lock.
 */
LocalStore::~LocalStore() {
    // Keep the reservation until LevelDB has finished background work and released its lock.
    db_.reset();
    ReleaseDirectory(directory_);
}

/**
 * @brief Read a key and distinguish a missing entry from a storage failure.
 * @param key Key bytes borrowed for this call.
 * @return The owned value, or std::nullopt if the key is absent.
 * @throws std::length_error If the key exceeds the encoding limit.
 * @throws std::runtime_error If LevelDB cannot read the value.
 */
std::optional<std::string> LocalStore::GetItem(std::string_view key) const {
    CheckEntrySize(key.size());

    // The output owns the bytes independently of the database handle.
    std::string value;
    const auto  status = db_->Get(CheckedRead(true), ToSlice(key), &value);

    // Preserve an empty stored value as a successful lookup.
    if (status.IsNotFound()) {
        return std::nullopt;
    }
    CheckStatus(status, "Read local store item");
    return value;
}

/**
 * @brief Persist a new value for a key, replacing any previous value.
 * @param key Key bytes borrowed for this call.
 * @param value Value bytes borrowed for this call.
 * @throws std::length_error If the combined key and value exceed the encoding limit.
 * @throws std::runtime_error If LevelDB cannot persist the value.
 */
void LocalStore::SetItem(std::string_view key, std::string_view value) {
    CheckEntrySize(key.size(), value.size());

    // Keep writes outside the interval between Clear's scan and commit.
    const std::lock_guard lock(write_mutex_);
    CheckStatus(
        db_->Put(SynchronousWrite(), ToSlice(key), ToSlice(value)), "Write local store item");
}

/**
 * @brief Persist the removal of a key, including when it is already absent.
 * @param key Key bytes borrowed for this call.
 * @throws std::length_error If the key exceeds the encoding limit.
 * @throws std::runtime_error If LevelDB cannot persist the deletion.
 */
void LocalStore::RemoveItem(std::string_view key) {
    CheckEntrySize(key.size());

    // Order deletions with the other mutations.
    const std::lock_guard lock(write_mutex_);
    CheckStatus(db_->Delete(SynchronousWrite(), ToSlice(key)), "Remove local store item");
}

/**
 * @brief Delete all stored keys in one atomic, synchronous batch.
 * @throws std::length_error If the entry count exceeds LevelDB's batch limit.
 * @throws std::runtime_error If LevelDB cannot scan or clear the database.
 */
void LocalStore::Clear() {
    // Block mutations until the set of keys observed by the iterator has been deleted.
    const std::lock_guard                    lock(write_mutex_);
    const std::unique_ptr<leveldb::Iterator> iterator(db_->NewIterator(CheckedRead(false)));
    iterator->SeekToFirst();

    // An empty database needs no write, but an iterator error must still be reported.
    if (!iterator->Valid()) {
        CheckStatus(iterator->status(), "Scan local store for clear");
        return;
    }

    // Collect every visible key before making any changes to the database.
    leveldb::WriteBatch deletions;
    int                 count = 0;
    for (; iterator->Valid(); iterator->Next()) {
        // LevelDB increments a signed entry count for every addition to the batch.
        if (count == std::numeric_limits<int>::max()) {
            throw std::length_error("Local store clear exceeds the LevelDB batch limit");
        }
        deletions.Delete(iterator->key());
        ++count;
    }
    CheckStatus(iterator->status(), "Scan local store for clear");
    CheckStatus(db_->Write(SynchronousWrite(), &deletions), "Clear local store");
}

/**
 * @brief Count the keys visible to a single database iterator.
 * @return The number of stored keys.
 * @throws std::runtime_error If LevelDB cannot complete the scan.
 */
std::size_t LocalStore::Length() const {
    // The iterator sees a consistent view even while other threads write.
    const std::unique_ptr<leveldb::Iterator> iterator(db_->NewIterator(CheckedRead(false)));
    std::size_t                              count = 0;
    for (iterator->SeekToFirst(); iterator->Valid(); iterator->Next()) {
        ++count;
    }
    CheckStatus(iterator->status(), "Count local store items");
    return count;
}

/**
 * @brief Find a key by its position in LevelDB's bytewise ordering.
 * @param index Zero-based position within the current set of keys.
 * @return The owned key, or std::nullopt if the index is out of range.
 * @throws std::runtime_error If LevelDB cannot complete the scan.
 */
std::optional<std::string> LocalStore::Key(std::size_t index) const {
    // Stop at the requested position or the end of the iterator's view.
    const std::unique_ptr<leveldb::Iterator> iterator(db_->NewIterator(CheckedRead(false)));
    iterator->SeekToFirst();
    while (iterator->Valid() && index > 0) {
        iterator->Next();
        --index;
    }
    CheckStatus(iterator->status(), "Read local store key");

    // Copy the key before releasing the iterator that owns its backing storage.
    if (iterator->Valid()) {
        return iterator->key().ToString();
    }
    return std::nullopt;
}

}  // namespace XOS
